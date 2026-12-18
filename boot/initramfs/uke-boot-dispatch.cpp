/* SPDX-License-Identifier: MIT */
#include "unified-payload.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/input.h>
#include <limits>
#include <limits.h>
#include <map>
#include <memory>
#include <poll.h>
#include <signal.h>
#include <span>
#include <stdexcept>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <system_error>
#include <unistd.h>
#include <utility>

#if defined(UKE_BOOT_DISPATCH_VM_FIXTURE) && !defined(__x86_64__)
#error "The QEMU fixture input is only available on the x86_64 test host."
#endif

#include "partition-readonly.h"
#include "../image/provision/android-super.hpp"
#include <sodium/crypto_hash_sha256.h>

namespace {

using uke::boot::Entry;
using uke::boot::Payload;
constexpr auto staging_directory = "/.uke-dispatch";
constexpr auto selection_record = "/.uke-boot-selection";
constexpr auto fedora_root_config = "/etc/cmdline.d/85-uke-unified-root.conf";
constexpr std::string_view fedora_root_arguments =
    "root=PARTLABEL=linux rootfstype=ext4 rootflags=rw\n";
constexpr auto next_init = "/.uke-init-next";
constexpr auto manifest_path = "/.uke-dispatch/manifest";
constexpr auto linux_payload = "/.uke-dispatch/linux.cpio.gz";
constexpr auto android_payload = "/.uke-dispatch/android.cpio.gz";
constexpr auto input_mount = "/.uke-dispatch/dev";
constexpr auto input_directory = "/.uke-dispatch/dev/input";
constexpr auto storage_sysfs = "/.uke-dispatch/sys";
#if defined(__aarch64__)
constexpr auto payload_machine = EM_AARCH64;
#elif defined(__x86_64__)
constexpr auto payload_machine = EM_X86_64;
#else
#error "Unsupported unified boot architecture."
#endif

void require(bool success, const char* action)
{
    if (!success)
        throw std::system_error(errno, std::generic_category(), action);
}

struct File {
    int fd;
    ~File() { if (fd >= 0) close(fd); }
};

std::string_view take_token(std::string_view& input, char delimiter)
{
    const auto length = input.find(delimiter);
    if (length == std::string_view::npos)
        throw std::runtime_error("incomplete payload manifest");
    const auto token = input.substr(0, length);
    input.remove_prefix(length + 1);
    return token;
}

std::size_t size_value(std::string_view value)
{
    std::size_t size = 0;
    const auto [end, error] = std::from_chars(value.begin(), value.end(), size);
    if (error != std::errc{} || end != value.end() || size == 0)
        throw std::runtime_error("invalid payload length");
    return size;
}

bool valid_id(std::string_view value)
{
    constexpr std::string_view allowed = "abcdefghijklmnopqrstuvwxyz0123456789.-_";
    return !value.empty() && value.size() <= 63 && value.front() != '.' &&
        value.find_first_not_of(allowed) == std::string_view::npos;
}

Payload payload_info(std::string_view compressed, std::string_view archive, std::string_view hash)
{
    if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string_view::npos)
        throw std::runtime_error("invalid payload SHA-256");
    return {size_value(compressed), size_value(archive), hash};
}

struct Profile {
    std::string_view id;
    Payload payload;
};

struct Manifest {
    std::string_view release;
    Profile linux_profile;
    Profile android_profile;
};

Profile take_profile(std::string_view line, std::string_view target)
{
    if (take_token(line, ' ') != target)
        throw std::runtime_error("unexpected target in payload manifest");
    const auto id = take_token(line, ' ');
    if (!valid_id(id))
        throw std::runtime_error("invalid payload profile ID");
    const auto compressed = take_token(line, ' ');
    const auto archive = take_token(line, ' ');
    return {id, payload_info(compressed, archive, line)};
}

Manifest parse_manifest(std::string_view manifest)
{
    if (take_token(manifest, '\n') != "uke-unified-payloads 1")
        throw std::runtime_error("unsupported payload manifest version");
    const auto release = take_token(manifest, '\n');
    if (!valid_id(release))
        throw std::runtime_error("invalid payload release ID");
    const auto linux_profile = take_profile(take_token(manifest, '\n'), "linux");
    const auto android_profile = take_profile(take_token(manifest, '\n'), "android");
    if (linux_profile.id != "linux" || !manifest.empty())
        throw std::runtime_error("unexpected profile or extra payload manifest data");
    return {release, linux_profile, android_profile};
}

std::string read_manifest(const char* path, bool trusted = false)
{
    File file{open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    require(file.fd >= 0, "open payload manifest");
    struct stat info {};
    require(fstat(file.fd, &info) == 0, "stat payload manifest");
    if (!S_ISREG(info.st_mode) || info.st_size <= 0 || info.st_size > 512 ||
        (trusted && (info.st_uid != 0 || info.st_gid != 0 || (info.st_mode & 07777) != 0400)))
        throw std::runtime_error("invalid payload manifest size");
    std::string text(static_cast<std::size_t>(info.st_size), '\0');
    const auto count = read(file.fd, text.data(), text.size());
    if (count != info.st_size)
        throw std::runtime_error("short payload manifest read");
    return text;
}

bool volume_key_device(std::string_view device)
{
    if (device == "gpio-keys")
        return true;
#ifdef UKE_BOOT_DISPATCH_VM_FIXTURE
    // The x86 QEMU fixture feeds the same KEY_VOLUMEUP evdev event via PS/2.
    return device == "AT Translated Set 2 keyboard";
#else
    return false;
#endif
}

int open_volume_key()
{
    const auto close_directory = [](DIR* dir) { closedir(dir); };
    std::unique_ptr<DIR, decltype(close_directory)> directory(opendir(input_directory), close_directory);
    if (!directory)
        return -1;
    File selected{-1};
    while (const auto* entry = readdir(directory.get())) {
        if (!std::string_view(entry->d_name).starts_with("event"))
            continue;
        File fd{openat(dirfd(directory.get()), entry->d_name,
                       O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC)};
        if (fd.fd < 0)
            continue;
        std::array<char, 64> name{};
        std::array<unsigned char, KEY_MAX / 8 + 1> supported{};
        constexpr auto mask = 1u << (KEY_VOLUMEUP % 8);
        if (ioctl(fd.fd, EVIOCGNAME(name.size()), name.data()) < 0)
            continue;
        const std::string_view device(name.data(), strnlen(name.data(), name.size()));
        if (!volume_key_device(device))
            continue;
        if (ioctl(fd.fd, EVIOCGBIT(EV_KEY, supported.size()), supported.data()) < 0 ||
            !(supported[KEY_VOLUMEUP / 8] & mask))
            continue;
        if (selected.fd >= 0)
            return -1;
        selected.fd = std::exchange(fd.fd, -1);
    }
    return std::exchange(selected.fd, -1);
}

using BootClock = std::chrono::steady_clock;

bool wait_for_volume_press(int fd, BootClock::time_point deadline)
{
    std::array<input_event, 32> events{};
    for (;;) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - BootClock::now());
        if (remaining.count() <= 0)
            return false;
        pollfd input{fd, POLLIN, 0};
        const int ready = poll(&input, 1, static_cast<int>(remaining.count()));
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0 || (input.revents & (POLLERR | POLLHUP | POLLNVAL)) || !(input.revents & POLLIN))
            return false;
        const auto bytes = read(fd, events.data(), sizeof(events));
        if (bytes < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (bytes <= 0 || static_cast<std::size_t>(bytes) % sizeof(input_event) || BootClock::now() >= deadline)
            return false;
        const auto batch = std::span(events).first(static_cast<std::size_t>(bytes) / sizeof(input_event));
        if (std::ranges::any_of(batch, [](const auto& event) {
                return event.type == EV_SYN && event.code == SYN_DROPPED;
            }))
            return false;
        if (std::ranges::any_of(batch, [](const auto& event) {
                return event.type == EV_KEY && event.code == KEY_VOLUMEUP && event.value == 1;
            }))
            return true;
    }
}

bool read_volume_key()
{
    const File input{open_volume_key()};
    if (input.fd < 0)
        return false;
    std::array<unsigned char, KEY_MAX / 8 + 1> pressed{};
    if (ioctl(input.fd, EVIOCGKEY(pressed.size()), pressed.data()) < 0)
        return false;
    constexpr auto mask = 1u << (KEY_VOLUMEUP % 8);
    if (pressed[KEY_VOLUMEUP / 8] & mask)
        return true;
    std::fputs("uke-boot-dispatch: press Volume Up now for Android\n", stderr);
    return wait_for_volume_press(input.fd, BootClock::now() + std::chrono::seconds(2));
}

enum class Selection { linux_default, android_key, android_fixture };

#ifdef UKE_BOOT_DISPATCH_VM_FIXTURE
bool fixture_android_requested()
{
    constexpr auto proc = "/.uke-dispatch/proc";
    require(mkdir(proc, 0700) == 0, "create fixture proc mountpoint");
    require(mount("proc", proc, "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) == 0,
            "mount fixture proc");
    bool android = false;
    {
        const File cmdline{open("/.uke-dispatch/proc/cmdline", O_RDONLY | O_CLOEXEC)};
        require(cmdline.fd >= 0, "open fixture cmdline");
        std::array<char, 4097> buffer{};
        const auto bytes = read(cmdline.fd, buffer.data(), buffer.size());
        if (bytes <= 0 || static_cast<std::size_t>(bytes) >= buffer.size())
            throw std::runtime_error("fixture cmdline exceeds buffer");
        auto line = std::string_view(buffer.data(), static_cast<std::size_t>(bytes));
        if (line.ends_with('\n'))
            line.remove_suffix(1);
        while (!line.empty()) {
            const auto key = line.find(' ') == std::string_view::npos ? std::exchange(line, {}) :
                take_token(line, ' ');
            if (key == "uke.dispatch.fixture=android")
                android = true;
        }
    }
    require(umount(proc) == 0, "unmount fixture proc");
    require(rmdir(proc) == 0, "remove fixture proc mountpoint");
    return android;
}
#endif

Selection select_target()
{
#ifdef UKE_BOOT_DISPATCH_VM_FIXTURE
    if (fixture_android_requested())
        return Selection::android_fixture;
#endif
    // Use an isolated devtmpfs mount. Android creates its own /dev mounts.
    require(mkdir(input_mount, 0700) == 0, "create selector input mountpoint");
    bool android = false;
    if (mount("devtmpfs", input_mount, "devtmpfs", MS_NOSUID | MS_NOEXEC, nullptr) == 0) {
        android = read_volume_key();
        require(umount(input_mount) == 0, "unmount selector devtmpfs");
    }
    require(rmdir(input_mount) == 0, "remove selector input mountpoint");
    return android ? Selection::android_key : Selection::linux_default;
}

struct Partition {
    std::string name;
    std::string disk;
    dev_t device{};
    unsigned long long start{};
    unsigned long long size{};
};

constexpr std::array<std::string_view, 5> android_partition_labels{
    "linux", "userdata", "metadata", "super", "persist"};
using AndroidPartitions = std::array<Partition, android_partition_labels.size()>;
constexpr auto missing_android_partitions =
    "separate linux, userdata, metadata, super and persist partitions are required";

constexpr auto close_stream = [](FILE* stream) { fclose(stream); };
using Stream = std::unique_ptr<FILE, decltype(close_stream)>;

unsigned long long read_sysfs_number(const std::string& path)
{
    Stream input(fopen(path.c_str(), "re"));
    unsigned long long value;
    if (!input || fscanf(input.get(), "%llu", &value) != 1)
        throw std::runtime_error("cannot read partition geometry");
    return value;
}

// Linux uses the same fitted controller path in its root guard.
template<std::size_t N>
bool find_partitions(std::string_view sysfs, const std::array<std::string_view, N>& labels,
                     std::array<Partition, N>& partitions, std::string_view boot_label = {},
                     std::string_view boot_uuid = {})
{
    bool found_boot = boot_uuid.empty();
    const std::string blocks = std::string(sysfs) + "/class/block/";
    const auto close_directory = [](DIR* dir) { closedir(dir); };
    std::unique_ptr<DIR, decltype(close_directory)> directory(opendir(blocks.c_str()), close_directory);
    require(directory != nullptr, "scan block partitions");
    while (const auto* entry = readdir(directory.get())) {
        const std::string path = blocks + entry->d_name;
        if (access((path + "/partition").c_str(), R_OK) != 0)
            continue;
        Stream event(fopen((path + "/uevent").c_str(), "re"));
        require(event != nullptr, "read partition identity");
        unsigned int major_number = 0, minor_number = 0;
        std::array<char, 4096> line{};
        auto label = labels.end();
        std::string uuid;
        while (fgets(line.data(), static_cast<int>(line.size()), event.get())) {
            const std::string_view field(line.data());
            if (field.starts_with("PARTNAME=") && field.ends_with('\n'))
                label = std::find(labels.begin(), labels.end(), field.substr(9, field.size() - 10));
            else if (field.starts_with("PARTUUID=") && field.ends_with('\n'))
                uuid = field.substr(9, field.size() - 10);
            else if (field.starts_with("MAJOR="))
                require(sscanf(line.data() + 6, "%u", &major_number) == 1, "read partition major");
            else if (field.starts_with("MINOR="))
                require(sscanf(line.data() + 6, "%u", &minor_number) == 1, "read partition minor");
        }
        if (!boot_uuid.empty() && uuid == boot_uuid) {
            if (found_boot || label == labels.end() || *label != boot_label)
                throw std::runtime_error("Android boot UUID is ambiguous or belongs to another partition");
            found_boot = true;
        }
        if (label == labels.end())
            continue;
        std::array<char, PATH_MAX> physical{};
        require(realpath(path.c_str(), physical.data()) != nullptr, "resolve physical partition path");
        const std::string_view resolved(physical.data());
        auto& partition = partitions[static_cast<std::size_t>(label - labels.begin())];
        if (!partition.name.empty() || major_number == 0 ||
            resolved.find("/1d84000.ufshc/") == std::string_view::npos ||
            resolved.find("/block/") == std::string_view::npos)
            throw std::runtime_error("ambiguous or non-Uke partition: " + std::string(*label));
        const auto start = read_sysfs_number(path + "/start");
        const auto size = read_sysfs_number(path + "/size");
        if (start == 0 || size == 0 || start > std::numeric_limits<unsigned long long>::max() - size)
            throw std::runtime_error("invalid partition geometry: " + std::string(*label));
        partition = {entry->d_name, std::string(resolved.substr(0, resolved.rfind('/'))),
                     makedev(major_number, minor_number), start, size};
    }
    if (!found_boot) throw std::runtime_error("Android boot UUID absent from partition events");
    return std::all_of(partitions.begin(), partitions.end(), [](const auto& partition) {
        return !partition.name.empty();
    });
}

// A requested ICE mode is not proof of the queue capabilities on this LU.
// Use the physical parent resolved from userdata, never a guessed disk name.
void check_android_crypto(const Partition& userdata)
{
    const auto queue = userdata.disk + "/queue/crypto/";
    const auto attribute = [&](const char* name) {
        Stream input(fopen((queue + name).c_str(), "re"));
        std::array<char, 64> buffer{};
        const auto count = input ? fread(buffer.data(), 1, buffer.size(), input.get()) : 0;
        if (count < 2 || count == buffer.size() || ferror(input.get()) || buffer[count - 1] != '\n')
            throw std::runtime_error(std::string("unavailable userdata crypto attribute: ") + name);
        return std::string(buffer.data(), count - 1);
    };
    const auto number = [&](const char* name, int base = 10) {
        const auto text = attribute(name);
        std::string_view digits(text);
        if (base == 16 && digits.starts_with("0x"))
            digits.remove_prefix(2);
        else if (base == 16)
            throw std::runtime_error(std::string("missing userdata crypto mask prefix: ") + name);
        unsigned int value{};
        const auto [end, error] = std::from_chars(digits.begin(), digits.end(), value, base);
        if (error != std::errc{} || end != digits.end())
            throw std::runtime_error(std::string("invalid userdata crypto attribute: ") + name);
        return value;
    };
    if (attribute("hw_wrapped_keys") != "supported")
        throw std::runtime_error("userdata requires hw_wrapped_keys support");
    if (!number("num_keyslots"))
        throw std::runtime_error("userdata num_keyslots is zero");
    // inlinecrypt_optimized selects IV_INO_LBLK_64. The blk-crypto
    // mode bitmap uses byte sizes, including the 4096-byte data unit.
    if (number("max_dun_bits") < 64)
        throw std::runtime_error("userdata max_dun_bits is below 64");
    if (!(number("modes/AES-256-XTS", 16) & 4096U))
        throw std::runtime_error("userdata modes/AES-256-XTS lacks 4096-byte units");
}

void check_android_layout(std::span<const Partition> partitions)
{
    for (std::size_t i = 0; i < partitions.size(); ++i) {
        const auto& left = partitions[i];
        for (std::size_t j = 0; j < i; ++j) {
            const auto& right = partitions[j];
            if (left.device == right.device || (left.disk == right.disk &&
                left.start < right.start + right.size && right.start < left.start + left.size))
                throw std::runtime_error("Android and Fedora partition roles overlap");
        }
    }
    check_android_crypto(partitions[1]);
}

template <std::size_t N>
std::array<unsigned char, N> read_at(int fd, off_t offset)
{
    std::array<unsigned char, N> bytes{};
    ssize_t count;
    do {
        count = pread(fd, bytes.data(), bytes.size(), offset);
    } while (count < 0 && errno == EINTR);
    if (count != static_cast<ssize_t>(bytes.size()))
        throw std::runtime_error("cannot read filesystem signature");
    return bytes;
}

// A failed first-stage mount may otherwise trigger Android's format policy.
// Include every secondary header location from the LUKS2 on-disk format.
void reject_linux_encryption(int fd)
{
    constexpr std::array<unsigned char, 6> primary{'L', 'U', 'K', 'S', 0xba, 0xbe};
    constexpr std::array<unsigned char, 6> secondary{'S', 'K', 'U', 'L', 0xba, 0xbe};
    if (read_at<6>(fd, 0) == primary)
        throw std::runtime_error("Android storage contains a LUKS header");
    for (off_t offset = 16 * 1024; offset <= 4 * 1024 * 1024; offset *= 2) {
        if (read_at<6>(fd, offset) == secondary)
            throw std::runtime_error("Android storage contains a LUKS header");
    }
}

void check_android_filesystems(int linux_fd, int userdata_fd, int metadata_fd)
{
    reject_linux_encryption(userdata_fd);
    reject_linux_encryption(metadata_fd);
    constexpr std::array<unsigned char, 2> ext_magic{0x53, 0xef};
    constexpr std::array<unsigned char, 4> f2fs_magic{0x10, 0x20, 0xf5, 0xf2};
    constexpr std::array<unsigned char, 10> linux_label{'U', 'K', 'E', '_', 'L', 'I', 'N', 'U', 'X', 0};
    constexpr std::array<unsigned char, 20> f2fs_linux_label{
        'U', 0, 'K', 0, 'E', 0, '_', 0, 'L', 0, 'I', 0, 'N', 0, 'U', 0, 'X', 0, 0, 0};
    if (read_at<2>(linux_fd, 1024 + 56) != ext_magic ||
        read_at<10>(linux_fd, 1024 + 120) != linux_label)
        throw std::runtime_error("linux is missing the provisioned Fedora root signature");
    constexpr std::array<unsigned char, 4> xfs_magic{'X', 'F', 'S', 'B'};
    constexpr std::array<unsigned char, 8> btrfs_magic{'_', 'B', 'H', 'R', 'f', 'S', '_', 'M'};
    if (read_at<2>(userdata_fd, 1024 + 56) == ext_magic || read_at<4>(userdata_fd, 0) == xfs_magic ||
        read_at<8>(userdata_fd, 65536 + 64) == btrfs_magic)
        throw std::runtime_error("userdata has an existing Linux filesystem signature");
    bool metadata_f2fs = false;
    // F2FS stores the UTF-16 volume name at byte 124 of each superblock.
    for (const off_t offset : {1024, 4096 + 1024}) {
        if (read_at<4>(userdata_fd, offset) == f2fs_magic &&
            read_at<20>(userdata_fd, offset + 124) == f2fs_linux_label)
            throw std::runtime_error("userdata contains a UKE_LINUX F2FS volume");
        if (read_at<4>(metadata_fd, offset) == f2fs_magic) {
            if (read_at<20>(metadata_fd, offset + 124) == f2fs_linux_label)
                throw std::runtime_error("metadata contains a UKE_LINUX F2FS volume");
            metadata_f2fs = true;
        }
    }
    if (!metadata_f2fs || read_at<2>(metadata_fd, 1024 + 56) == ext_magic)
        throw std::runtime_error("metadata is missing the required F2FS filesystem signature");
}

int open_partition(const Partition& partition, const char* dev = input_mount, bool exclusive = false)
{
    const std::string path = std::string(dev) + "/" + partition.name;
    File file{open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (exclusive ? O_EXCL : 0))};
    require(file.fd >= 0, "open partition read-only");
    struct stat status {};
    require(fstat(file.fd, &status) == 0, "stat partition device");
    if (!S_ISBLK(status.st_mode) || status.st_rdev != partition.device)
        throw std::runtime_error("partition node does not match the kernel device number");
    return std::exchange(file.fd, -1);
}

void protect_android_partition(const Partition& partition, const char* dev)
{
    const File device{open_partition(partition, dev, true)};
    if (!uke::boot::set_partition_readonly(device.fd))
        throw std::runtime_error("cannot protect partition before Android boot: " + partition.name);
}

void protect_android_persist(const Partition& persist, const char* dev = input_mount)
{
    // Android fs_mgr can run fsck on dirty ext4 even without the fstab check flag.
    protect_android_partition(persist, dev);
}

void load_android_storage_module(const std::string& directory, const char* module,
                                 const char* parameters)
{
    const File file{open((directory + module).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    require(file.fd >= 0, "open verified early UFS module");
    if (syscall(SYS_finit_module, file.fd, parameters, 0) != 0 && errno != EEXIST)
        throw std::system_error(errno, std::generic_category(), module);
}

void guard_android_storage(std::string_view release)
{
    constexpr auto flags = MS_RDONLY | MS_NOSUID | MS_NOEXEC;
    require(mkdir(storage_sysfs, 0700) == 0, "create selector sysfs mountpoint");
    require(mount("sysfs", storage_sysfs, "sysfs", flags | MS_NODEV, nullptr) == 0, "mount selector sysfs");

    // Select the Android wrapped-key mode before UFS probes ICE.
    const std::string module_root = "/lib/modules/" + std::string(release) + "/kernel/drivers/";
    load_android_storage_module(module_root, "phy/qualcomm/phy-qcom-qmp-ufs.ko", "");
    load_android_storage_module(module_root, "soc/qcom/qcom_ice.ko", "use_wrapped_keys=1");
    {
        const std::string path = std::string(storage_sysfs) + "/module/qcom_ice/parameters/use_wrapped_keys";
        const Stream mode(fopen(path.c_str(), "re"));
        if (!mode || fgetc(mode.get()) != 'Y' || fgetc(mode.get()) != '\n' ||
            fgetc(mode.get()) != EOF || ferror(mode.get()))
            throw std::runtime_error("Android requires the ICE hardware-wrapped key setting");
    }
    load_android_storage_module(module_root, "ufs/host/ufs-qcom.ko", "");

    require(mkdir(input_mount, 0700) == 0, "create selector device mountpoint");
    require(mount("devtmpfs", input_mount, "devtmpfs", flags, nullptr) == 0, "mount selector devtmpfs");
    AndroidPartitions partitions;
    for (int seconds = 0; !find_partitions(storage_sysfs, android_partition_labels, partitions); ++seconds) {
        if (seconds == 44)
            throw std::runtime_error(missing_android_partitions);
        partitions = {};
        sleep(1);
    }
    check_android_layout(partitions);
    {
        const File linux{open_partition(partitions[0])};
        const File userdata{open_partition(partitions[1])};
        const File metadata{open_partition(partitions[2])};
        const File super{open_partition(partitions[3])};
        check_android_filesystems(linux.fd, userdata.fd, metadata.fd);
    }
    protect_android_partition(partitions[0], input_mount);
    protect_android_persist(partitions.back());
    require(umount(input_mount) == 0, "unmount selector devtmpfs");
    require(umount(storage_sysfs) == 0, "unmount selector sysfs");
    require(rmdir(input_mount) == 0, "remove selector device mountpoint");
    require(rmdir(storage_sysfs) == 0, "remove selector sysfs mountpoint");
}

std::string filesystem_path(std::string_view entry, std::string_view root)
{
    if (root.empty() && entry == "init")
        return next_init;
    return std::string(root) + "/" + std::string(entry);
}

void write_all(int fd, std::span<const unsigned char> bytes)
{
    while (!bytes.empty()) {
        const auto count = write(fd, bytes.data(), bytes.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count == 0)
            throw std::runtime_error("short payload write");
        require(count > 0, "write payload file");
        bytes = bytes.subspan(static_cast<std::size_t>(count));
    }
}

void apply_metadata(const std::string& path, const Entry& entry)
{
    const bool symlink = S_ISLNK(entry.mode);
    require(lchown(path.c_str(), entry.uid, entry.gid) == 0, "set payload owner");
    if (!symlink)
        require(chmod(path.c_str(), entry.mode & 07777u) == 0, "set payload permissions");
    const timespec times[]{{entry.mtime, 0}, {entry.mtime, 0}};
    require(utimensat(AT_FDCWD, path.c_str(), times, AT_SYMLINK_NOFOLLOW) == 0,
            "set payload mtime");
}

void extract_entry(const Entry& entry, std::string_view root)
{
    const auto path = filesystem_path(entry.path, root);
    if (S_ISREG(entry.mode)) {
        File file{open(path.c_str(), O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600)};
        require(file.fd >= 0, "create payload file");
        write_all(file.fd, entry.contents);
    } else if (S_ISLNK(entry.mode)) {
        const auto target = std::string(reinterpret_cast<const char*>(entry.contents.data()),
                                        entry.contents.size());
        require(symlink(target.c_str(), path.c_str()) == 0, "create payload symlink");
    } else {
        if (!root.empty())
            return; // Android first stage creates its own device nodes.
        // Kernel PID 1 already has the original console open. Keep the single
        // canonical console node from the common archive in place.
        struct stat console {};
        require(lstat(path.c_str(), &console) == 0, "read common console");
        if (!S_ISCHR(console.st_mode) || console.st_rdev != makedev(5, 1))
            throw std::runtime_error("unexpected common console");
    }
    apply_metadata(path, entry);
}

void extract_payload(std::vector<Entry> entries, std::string_view root = {})
{
    std::ranges::sort(entries, {}, &Entry::path);
    for (const auto& entry : entries) {
        if (!S_ISDIR(entry.mode) || entry.path == ".")
            continue;
        const auto path = filesystem_path(entry.path, root);
        if (!root.empty() || entry.path != "dev") {
            require(mkdir(path.c_str(), 0700) == 0, "create payload directory");
            continue;
        }
        struct stat dev {};
        require(lstat(path.c_str(), &dev) == 0, "read common /dev");
        if (!S_ISDIR(dev.st_mode))
            throw std::runtime_error("common /dev must be a directory");
    }

    for (const auto& entry : entries) {
        if (!S_ISDIR(entry.mode) && entry.link_source.empty())
            extract_entry(entry, root);
    }
    for (const auto& entry : entries) {
        if (!entry.link_source.empty())
            require(link(filesystem_path(entry.link_source, root).c_str(), filesystem_path(entry.path, root).c_str()) == 0,
                    "create payload hardlink");
    }
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (S_ISDIR(it->mode) && it->path != ".")
            apply_metadata(filesystem_path(it->path, root), *it);
    }
}

struct SystemdAndroid {
    std::string_view release;
    Payload payload;
    std::size_t vbmeta_bytes;
    std::string_view vbmeta_sha;
};

SystemdAndroid systemd_manifest(std::string_view input)
{
    if (take_token(input, '\n') != "uke-android-first-stage 1")
        throw std::runtime_error("invalid systemd Android manifest version");
    const auto release = take_token(input, '\n');
    auto payload_line = take_token(input, '\n');
    const auto compressed = take_token(payload_line, ' ');
    const auto expanded = take_token(payload_line, ' ');
    auto avb_line = take_token(input, '\n');
    const auto vbmeta_bytes = size_value(take_token(avb_line, ' '));
    if (!valid_id(release) || !input.empty() || vbmeta_bytes < 256 || vbmeta_bytes > 8192)
        throw std::runtime_error("invalid systemd Android manifest fields");
    const auto avb = payload_info("1", "1", avb_line);
    return {release, payload_info(compressed, expanded, payload_line), vbmeta_bytes, avb.sha256};
}

// AVB header integers are big-endian. This is an extra refusal gate on
// the actual slot, independent of the child pin and bootloader verification.
std::array<unsigned char, 256> check_avb_policy(int fd)
{
    const auto header = read_at<256>(fd, 0);
    const auto word = [&](unsigned pos) {
        return (std::uint32_t(header[pos]) << 24) | (std::uint32_t(header[pos + 1]) << 16) |
               (std::uint32_t(header[pos + 2]) << 8) | std::uint32_t(header[pos + 3]);
    };
    if (std::memcmp(header.data(), "AVB0", 4) || word(28) == 0 || word(28) > 6)
        throw std::runtime_error("missing or unsupported Android AVB signing algorithm");
    if (word(120) != 0)
        throw std::runtime_error("Android AVB verification flags must be zero");
    return header;
}

void verify_vbmeta(int fd, const SystemdAndroid& manifest)
{
    std::array<unsigned char, 8192> data{};
    const auto bytes = std::span(data).first(manifest.vbmeta_bytes);
    ssize_t count;
    do {
        count = pread(fd, bytes.data(), bytes.size(), 0);
    } while (count < 0 && errno == EINTR);
    if (count != static_cast<ssize_t>(bytes.size()) ||
        std::memcmp(bytes.data(), "AVB0", 4) != 0 ||
        uke::boot::payload_sha256(bytes) != manifest.vbmeta_sha)
        throw std::runtime_error("Android vbmeta_system does not match the signed ramdisk cohort");
}

std::string read_boot_parameter_file(const char* path, bool optional = false)
{
    const File file{open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    if (file.fd < 0 && optional && errno == ENOENT)
        return {};
    require(file.fd >= 0, "open boot parameters");
    std::array<char, 16385> bytes{};
    std::size_t size = 0;
    while (size < bytes.size()) {
        const auto count = read(file.fd, bytes.data() + size, bytes.size() - size);
        if (count < 0 && errno == EINTR)
            continue;
        require(count >= 0, "read boot parameters");
        if (count == 0)
            return {bytes.data(), size};
        size += static_cast<std::size_t>(count);
    }
    throw std::runtime_error("boot parameters exceed their bound");
}

std::string_view trim_parameter(std::string_view value)
{
    constexpr auto whitespace = " \t\r\n";
    const auto first = value.find_first_not_of(whitespace);
    if (first == value.npos)
        return {};
    return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
}

std::string android_property(std::string_view cmdline, std::string_view bootconfig, std::string_view key)
{
    const auto parse = [key](std::string_view text, char delimiter) {
        std::string result;
        for (text = trim_parameter(text); !text.empty(); text = trim_parameter(text)) {
            const auto token = text.find(delimiter) == text.npos ? std::exchange(text, {}) :
                take_token(text, delimiter);
            const auto equal = token.find('=');
            if (equal == token.npos || trim_parameter(token.substr(0, equal)) != key)
                continue;
            auto value = trim_parameter(token.substr(equal + 1));
            if (delimiter == '\n' && value.size() > 1 && value.front() == '"' && value.back() == '"')
                value = value.substr(1, value.size() - 2);
            if (!result.empty() || value.empty())
                throw std::runtime_error("empty or repeated Android boot property");
            result = value;
        }
        return result;
    };
    auto command = parse(cmdline, ' ');
    const auto config = parse(bootconfig, '\n');
    if (command.empty())
        command = config;
    if (!config.empty() && config != command)
        throw std::runtime_error("conflicting Android boot properties");
    return command;
}

std::string android_slot(std::string_view cmdline, std::string_view bootconfig)
{
    const auto slot = android_property(cmdline, bootconfig, "androidboot.slot_suffix");
    if (slot != "_a" && slot != "_b")
        throw std::runtime_error("cannot identify the running Android boot slot");
    return slot;
}

// The Uke product has one chained vbmeta_system. Android's first stage
// hashes the two unpadded structures in this order. Catch a stale boot
// handoff while returning to the Fedora selector is still possible.
void check_avb_handoff(int root, int child, std::string_view cmdline, std::string_view config)
{
    if (android_property(cmdline, config, "androidboot.vbmeta.hash_alg") != "sha256")
        throw std::runtime_error("missing or unsupported Android vbmeta hash algorithm");
    constexpr std::size_t limit = 8192;
    std::array<unsigned char, 2 * limit> chain{};
    std::size_t used = 0;
    for (int fd : {root, child}) {
        const auto header = check_avb_policy(fd);
        const auto length = [&](unsigned position) {
            std::uint64_t bytes = 0;
            for (unsigned i = 0; i < 8; ++i)
                bytes = (bytes << 8) | header[position + i];
            if (!bytes || bytes > limit || bytes % 64)
                throw std::runtime_error("invalid Android vbmeta block length");
            return static_cast<std::size_t>(bytes);
        };
        const auto size = header.size() + length(12) + length(20);
        if (size > limit)
            throw std::runtime_error("Android vbmeta exceeds the Uke size limit");
        auto* target = chain.data() + used;
        ssize_t count;
        do {
            count = pread(fd, target, size, 0);
        } while (count < 0 && errno == EINTR);
        if (count != static_cast<ssize_t>(size) || !std::equal(header.begin(), header.end(), target))
            throw std::runtime_error("short or inconsistent Android vbmeta");
        used += size;
    }
    if (android_property(cmdline, config, "androidboot.vbmeta.size") != std::to_string(used) ||
        android_property(cmdline, config, "androidboot.vbmeta.digest") !=
            uke::boot::payload_sha256(std::span(chain).first(used)))
        throw std::runtime_error("Android vbmeta differs from the running boot handoff");
}

// Android 17 gives a boot partition UUID precedence over the controller.
// Uke needs the controller when boot and super live on different LUs.
struct SharedLabels {
    std::string slot;
    std::string uuid;
    std::string controller;
    std::string alias;
};
// In addition to AVB and slot metadata the Uke vendor boot uses three
// firmware mounts, two writable FAT volumes and the QTEE SSD listener.
// Check their identities and ranges through sysfs only. Never open them here.
using SharedPartitions = std::array<Partition, android_partition_labels.size() + 14>;

SharedLabels shared_labels(std::string_view cmdline, std::string_view config)
{
    const auto slot = android_slot(cmdline, config);
    const auto uuid = android_property(cmdline, config, "androidboot.boot_part_uuid");
    if (!uuid.empty()) {
        bool valid = uuid.size() == 36 && uuid != "00000000-0000-0000-0000-000000000000";
        for (std::size_t n = 0; valid && n < uuid.size(); ++n) {
            const bool dash = n == 8 || n == 13 || n == 18 || n == 23;
            constexpr std::string_view hex = "0123456789abcdef";
            valid = dash ? uuid[n] == '-' : hex.find(uuid[n]) != hex.npos;
        }
        if (!valid) throw std::runtime_error("Android boot UUID must match lowercase Linux PARTUUID format");
    }
    auto controller = android_property(cmdline, config, "androidboot.boot_devices");
    const auto singular = android_property(cmdline, config, "androidboot.boot_device");
    if (controller.empty())
        controller = singular;
    else if (!singular.empty() && singular != controller)
        throw std::runtime_error("conflicting Android boot controllers");
    return {slot, uuid, controller, android_property(cmdline, config, "androidboot.bootdevice")};
}

bool find_partitions(std::string_view sysfs, const SharedLabels& request, SharedPartitions& partitions)
{
    const auto& [slot, uuid, controller, alias] = request;
    const std::array names{"vbmeta_system" + slot, "vbmeta" + slot, "boot" + slot, "dtbo" + slot,
                           "init_boot" + slot, "recovery" + slot, "vendor_boot" + slot, std::string("misc"),
                           "modem" + slot, "dsp" + slot, "bluetooth" + slot,
                           std::string("qmcs"), std::string("spunvm"), std::string("ssd")};
    std::array<std::string_view, android_partition_labels.size() + names.size()> labels{};
    auto next = std::copy(android_partition_labels.begin(), android_partition_labels.end(), labels.begin());
    std::copy(names.begin(), names.end(), next);
    if (!find_partitions(sysfs, labels, partitions, names[2], uuid))
        return false;
    if (!uuid.empty()) {
        // The Fedora root is not part of Android's block device lookup.
        const auto& boot = partitions[android_partition_labels.size() + 2];
        for (std::size_t i = 1; i < partitions.size(); ++i)
            if (partitions[i].disk != boot.disk)
                throw std::runtime_error("Android boot UUID hides required partitions on other UFS logical units");
    }
    // UUID discovery cannot provide the alias expanded by vendor init.
    if (alias != "1d84000.ufshc" ||
        ((uuid.empty() || !controller.empty()) && controller != "soc/1d84000.ufshc")) {
        throw std::runtime_error("missing or incorrect Uke UFS controller or vendor bootdevice alias");
    }
    return true;
}

void check_shared_handoff(std::string_view cmdline)
{
    bool shared = false, admitted = false;
    for (cmdline = trim_parameter(cmdline); !cmdline.empty(); cmdline = trim_parameter(cmdline)) {
        const auto token = cmdline.find(' ') == cmdline.npos ? std::exchange(cmdline, {}) :
            take_token(cmdline, ' ');
        if (token.starts_with("senemos.boot=")) {
            if (shared || token != "senemos.boot=shared-v1")
                throw std::runtime_error("ambiguous Senemos boot profile");
            shared = true;
        }
        if (token.starts_with("senemos.android_handoff=")) {
            if (admitted || token != "senemos.android_handoff=valid")
                throw std::runtime_error("ambiguous Senemos Android handoff");
            admitted = true;
        }
    }
    if (!shared || !admitted)
        throw std::runtime_error("the running Senemos kernel did not admit the Android boot properties");
}

// The historical Axion packaging inspector also handles donor ramdisks.
// A live shared boot additionally requires the provisioned Uke mount policy.
using LogicalMounts = std::map<std::string_view, unsigned>;

LogicalMounts check_dualboot_fstab(std::string_view text)
{
    using View = std::string_view;
    const auto check = [](bool ok) {
        if (!ok) throw std::runtime_error("unsafe or incomplete dual-boot fstab");
    };
    check(!text.empty() && text.size() <= 65536 && text.find('\0') == View::npos);
    const auto options = [&](View list) {
        std::map<View, View> result;
        while (!list.empty()) {
            const auto option = list.find(',') == View::npos ? std::exchange(list, {}) : take_token(list, ',');
            const auto key = option.substr(0, option.find('='));
            check(!key.empty() && key != "formattable" && result.emplace(key, option).second);
        }
        return result;
    };
    const auto device = [](View source) {
        for (const View prefix : {"/dev/block/by-name/", "/dev/block/bootdevice/by-name/"}) {
            if (source.starts_with(prefix)) return source.substr(prefix.size());
        }
        return View{};
    };
    bool data = false, metadata = false, persist = false;
    std::map<View, unsigned> logical;
    std::map<View, unsigned> auxiliary;
    while (!text.empty()) {
        auto line = text.find('\n') == View::npos ? std::exchange(text, {}) : take_token(text, '\n');
        line = trim_parameter(line);
        if (line.empty() || line.front() == '#') continue;
        std::array<View, 5> fields;
        for (auto& field : fields) {
            const auto end = line.find_first_of(" \t");
            field = line.substr(0, end);
            check(!field.empty());
            line = end == View::npos ? View{} : trim_parameter(line.substr(end));
        }
        check(line.empty() || line.front() == '#');
        const auto [source, path, kind, mount_options, fs_options] = fields;
        auto mount = options(mount_options);
        auto fs = options(fs_options);
        const auto label = device(source);
        const auto leaf = source.substr(source.rfind('/') + 1);
        check(leaf != "linux" && leaf != "uke_boot_state" && leaf != "fedora_rescue");
        check(!fs.contains("slotselect_other") && !fs.contains("avb_keys") &&
              !fs.contains("recoveryonly") && !fs.contains("user_devices") &&
              !mount.contains("bind") && !mount.contains("rbind") && !mount.contains("remount"));
        if (path == "/data" || path == "/metadata" || path == "/mnt/vendor/persist")
            check(!fs.contains("logical") && !fs.contains("slotselect") && !fs.contains("nofail"));
        const auto flag = [&](View key) { return fs[key] == key; };
        if (path == "/data" || leaf == "userdata") {
            check(!data && path == "/data" && label == "userdata" && kind == "f2fs" &&
                  !fs.contains("first_stage_mount") && !fs.contains("voldmanaged") &&
                  mount["inlinecrypt"] == "inlinecrypt" && flag("latemount") && flag("wait") &&
                  fs["keydirectory"] == "keydirectory=/metadata/vold/metadata_encryption" &&
                  fs["fileencryption"] == "fileencryption=aes-256-xts:aes-256-cts:v2+inlinecrypt_optimized+wrappedkey_v0" &&
                  fs["metadata_encryption"] == "metadata_encryption=aes-256-xts:wrappedkey_v0");
            data = true;
        } else if (path == "/metadata" || leaf == "metadata") {
            check(!metadata && path == "/metadata" && label == "metadata" && kind == "f2fs" &&
                  flag("first_stage_mount") && flag("wait") && !fs.contains("latemount") &&
                  !fs.contains("voldmanaged"));
            metadata = true;
        } else if (path == "/mnt/vendor/persist" || leaf == "persist") {
            check(!persist && path == "/mnt/vendor/persist" && label == "persist" && kind == "ext4" &&
                  mount["ro"] == "ro" && mount["noload"] == "noload" && !mount.contains("rw") &&
                  fs_options == "wait");
            persist = true;
        } else if (path == "/system" || path == "/system_ext" || path == "/product" ||
                   path == "/vendor" || path == "/odm" || path == "/vendor_dlkm" ||
                   path == "/system_dlkm" || path == "/odm_dlkm") {
            const bool system = path == "/system" || path == "/system_ext" || path == "/product";
            const unsigned bit = kind == "erofs" ? 1 : kind == "ext4" ? 2 : 0;
            check(source == path.substr(1) && bit && !(logical[path] & bit) &&
                  mount["ro"] == "ro" && !mount.contains("rw") && flag("logical") &&
                  flag("slotselect") && flag("first_stage_mount") && !fs.contains("nofail") &&
                  fs["avb"] == (system ? "avb=vbmeta_system" : "avb=vbmeta"));
            logical[path] |= bit;
        } else {
            // Never pass through a raw UFS path, an arbitrary alias or a
            // second mount of a protected volume under another name.
            check(++auxiliary[path] == 1);
            if (path == "/boot" || path == "/init_boot" || path == "/vendor_boot" ||
                path == "/dtbo" || path == "/recovery") {
                check(label == path.substr(1) && kind == "emmc" && mount_options == "defaults" &&
                      fs.size() == 3 && flag("slotselect") && flag("first_stage_mount") &&
                      fs["avb"] == "avb=vbmeta");
            } else if (path == "/misc") {
                check(label == "misc" && kind == "emmc" && mount_options == "defaults" && fs_options == "defaults");
            } else if (path == "/storage/sdcard1" || path == "/storage/usbotg") {
                const bool sd = path == "/storage/sdcard1";
                check(source == (sd ? "/devices/platform/soc/8804000.sdhci/mmc_host*" :
                                      "/devices/platform/soc/*.ssusb/*.dwc3/xhci-hcd.*.auto*") &&
                      kind == "vfat" && mount_options == "nosuid,nodev" &&
                      fs_options == (sd ? "wait,voldmanaged=sdcard1:auto,encryptable=footer" :
                                          "wait,voldmanaged=usbotg:auto"));
            } else if (path == "/vendor/firmware_mnt" || path == "/vendor/dsp" || path == "/vendor/bt_firmware") {
                check(label == (path == "/vendor/dsp" ? "dsp" :
                                path == "/vendor/firmware_mnt" ? "modem" : "bluetooth") &&
                      kind == (label == "dsp" ? "ext4" : "vfat") && mount["ro"] == "ro" &&
                      !mount.contains("rw") && fs_options == "wait,slotselect");
            } else {
                check((path == "/mnt/vendor/qmcs" || path == "/mnt/vendor/spunvm") &&
                      label == path.substr(path.rfind('/') + 1) && kind == "vfat" &&
                      mount["nosuid"] == "nosuid" && mount["nodev"] == "nodev" && fs_options == "wait,check");
            }
        }
    }
    check(data && metadata && logical["/system"] && logical["/vendor"] && logical["/product"]);
    return logical;
}

// A valid super geometry can describe an empty slot. Check every logical
// first-stage mount before committing to Android. AVB still verifies content.
void check_android_super(int fd, std::uint64_t sectors, std::string_view suffix,
                         const LogicalMounts& mounts)
{
    if ((suffix != "_a" && suffix != "_b") || sectors > UINT64_MAX / 512 || mounts.empty())
        throw std::runtime_error("invalid Android super request");
    const auto read_metadata = [](int input, std::uint64_t offset, std::size_t length) {
        uke::lp::Bytes bytes(length);
        ssize_t count;
        do {
            count = pread(input, bytes.data(), length, static_cast<off_t>(offset));
        } while (count < 0 && errno == EINTR);
        if (count != static_cast<ssize_t>(length))
            throw std::runtime_error("cannot read Android super metadata");
        return bytes;
    };
    const auto layout = uke::lp::read_super(fd, sectors * 512, suffix == "_b", read_metadata,
        [](const unsigned char* data, std::size_t size, unsigned char* hash) {
            static_assert(crypto_hash_sha256_BYTES == 32);
            return crypto_hash_sha256(hash, data, size) == 0;
        });
    for (const auto& [mount, types] : mounts) {
        const auto name = std::string(mount.substr(1)) + std::string(suffix);
        const auto part = layout.partitions.find(name);
        if (part == layout.partitions.end() || part->second.empty() ||
            !(layout.attributes.at(name) & 1U) ||
            std::ranges::any_of(part->second, [](const auto& extent) {
                return extent.zero || extent.offset % 4096 || extent.size % 4096;
            }))
            throw std::runtime_error("missing or unusable Android logical partition: " + name);
    }
    if (!layout.unchanged(fd, read_metadata))
        throw std::runtime_error("Android super metadata changed during probe");
}

std::vector<Entry> systemd_android_entries(std::span<const unsigned char> archive, bool shared = true,
                                           LogicalMounts* required = nullptr)
{
    auto entries = uke::boot::inspect_archive(archive, EM_AARCH64, uke::boot::Archive::android);
    const auto init = std::ranges::find(entries, "init", &Entry::path);
    const auto fstab = std::ranges::find(entries, "first_stage_ramdisk/fstab.qcom", &Entry::path);
    if (init == entries.end() || (init->mode != (S_IFREG | 0750) && init->mode != (S_IFREG | 0755)) || init->uid || init->gid ||
        fstab == entries.end() || fstab->mode != (S_IFREG | 0644) || fstab->uid || fstab->gid ||
        fstab->contents.empty())
        throw std::runtime_error("unexpected Android first-stage init or fstab");
    if (shared) {
        auto mounts = check_dualboot_fstab({reinterpret_cast<const char*>(fstab->contents.data()),
                                            fstab->contents.size()});
        if (required) *required = std::move(mounts);
    }
    return entries;
}

void stage_android_root(std::vector<Entry> entries, const char* root, const Partition* persist = nullptr)
{
    require(mkdir(root, 0755) == 0, "create Android switch-root directory");
    if (mount("tmpfs", root, "tmpfs", MS_NOSUID, "mode=0755,size=160m") != 0) {
        const int error = errno;
        rmdir(root);
        throw std::system_error(error, std::generic_category(), "mount Android ramdisk");
    }
    try {
        extract_payload(std::move(entries), root);
        for (const auto* name : {"dev", "proc", "sys", "run"}) {
            const auto path = filesystem_path(name, root);
            struct stat info {};
            if (mkdir(path.c_str(), 0755) != 0 &&
                (errno != EEXIST || lstat(path.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)))
                throw std::runtime_error("invalid Android mountpoint: " + path);
        }
        const auto init = filesystem_path("init", root);
        struct stat info {};
        require(lstat(init.c_str(), &info) == 0, "stat staged Android init");
        const auto mode = info.st_mode & 07777;
        if (!S_ISREG(info.st_mode) || info.st_uid != 0 || info.st_gid != 0 || (mode != 0750 && mode != 0755))
            throw std::runtime_error("Android switch-root requires a root-owned executable /init");
        if (persist)
            protect_android_persist(*persist, "/dev");
    } catch (...) {
        umount(root);
        rmdir(root);
        throw;
    }
}

void systemd_android(int argc, char** argv)
{
    const bool prepare = std::string_view(argv[1]) == "prepare";
    constexpr auto root = "/sysroot.android";
    if ((prepare && (argc != 6 || std::string_view(argv[5]) != root)) ||
        (!prepare && argc != 5) || geteuid() != 0)
        throw std::runtime_error("invalid Android handoff invocation");
    constexpr auto artifact = "/usr/lib/uke-shared-android/first-stage.cpio.gz";
    const auto text = read_manifest("/usr/lib/uke-shared-android/manifest", true);
    const auto manifest = systemd_manifest(text);
    struct utsname running {};
    require(uname(&running) == 0, "read running kernel");
    if (manifest.release != running.release || manifest.release != argv[4])
        throw std::runtime_error("Android ramdisk and running kernel releases differ");
    {
        const Stream mode(fopen("/sys/module/qcom_ice/parameters/use_wrapped_keys", "re"));
        if (!mode || fgetc(mode.get()) != 'Y' || fgetc(mode.get()) != '\n' ||
            fgetc(mode.get()) != EOF || ferror(mode.get()))
            throw std::runtime_error("Android requires the running ICE wrapped-key profile");
    }
    const auto cmdline = read_boot_parameter_file("/proc/cmdline");
    check_shared_handoff(cmdline);
    const auto config = read_boot_parameter_file("/proc/bootconfig", true);
    const auto labels = shared_labels(cmdline, config);
    SharedPartitions partitions;
    if (!find_partitions("/sys", labels, partitions))
        throw std::runtime_error("required shared Android storage is unavailable");
    check_android_layout(partitions);
    const std::string dev = "/dev/";
    if (argv[2] != dev + partitions[1].name || argv[3] != dev + partitions[3].name)
        throw std::runtime_error("Android data and super differ from the registered UFS devices");
    const auto archive = uke::boot::load_payload(artifact, manifest.payload);
    LogicalMounts mounts;
    auto entries = systemd_android_entries(archive, true, &mounts);
    {
        const File linux{open_partition(partitions[0], "/dev")};
        const File userdata{open_partition(partitions[1], "/dev")};
        const File metadata{open_partition(partitions[2], "/dev")};
        const File super{open_partition(partitions[3], "/dev")};
        const File avb{open_partition(partitions[5], "/dev")};
        const File root_avb{open_partition(partitions[6], "/dev")};
        check_avb_handoff(root_avb.fd, avb.fd, cmdline, config);
        check_android_filesystems(linux.fd, userdata.fd, metadata.fd);
        check_android_super(super.fd, partitions[3].size, labels.slot, mounts);
        verify_vbmeta(avb.fd, manifest);
    }
    // The shared selector also probes Android before booting Fedora.
    // Take ownership only after selection, with recovery on failure.
    if (!prepare) return;
    protect_android_partition(partitions[0], "/dev");
    stage_android_root(std::move(entries), root, &partitions[4]);
}

void write_boot_file(const char* path, std::string_view contents)
{
    File output{open(path, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600)};
    require(output.fd >= 0, "create boot handoff file");
    require(fchmod(output.fd, 0600) == 0, "set boot handoff file mode");
    write_all(output.fd, {reinterpret_cast<const unsigned char*>(contents.data()), contents.size()});
}

void record_selection(const Manifest& manifest, Selection selection)
{
    const bool android = selection != Selection::linux_default;
    std::string record = "schema_version=1\n";
    record += android ? "target_os=android\nandroid_bootstrap_id=" : "target_os=linux\nlinux_root_profile=";
    record += android ? manifest.android_profile.id : manifest.linux_profile.id;
    record += "\nsource=";
    switch (selection) {
    case Selection::linux_default: record += "default"; break;
    case Selection::android_key: record += "physical-key"; break;
    case Selection::android_fixture: record += "fixture"; break;
    }
    record += "\nrelease_id=";
    record += manifest.release;
    record += '\n';
    write_boot_file(selection_record, record);
    if (!android)
        write_boot_file(fedora_root_config, fedora_root_arguments);
}

void dispatch()
{
    const auto text = read_manifest(manifest_path);
    const auto manifest = parse_manifest(text);
    struct utsname kernel {};
    require(uname(&kernel) == 0, "read kernel release");
    if (manifest.release != kernel.release)
        throw std::runtime_error("payload manifest release does not match kernel");

    const auto selection = select_target();
    const bool android = selection != Selection::linux_default;
    const auto& profile = android ? manifest.android_profile : manifest.linux_profile;
    {
        const auto archive = uke::boot::load_payload(android ? android_payload : linux_payload, profile.payload);
        const auto kind = android ? uke::boot::Archive::android : uke::boot::Archive::linux;
        extract_payload(uke::boot::inspect_archive(archive, payload_machine, kind));
    }
    if (android && profile.id != "fixture")
        guard_android_storage(manifest.release);
    record_selection(manifest, selection);
    for (const auto* path : {linux_payload, android_payload, manifest_path})
        require(unlink(path) == 0, "remove staged payload input");
    require(rmdir(staging_directory) == 0, "remove selector staging directory");
    require(rename(next_init, "/init") == 0, "replace selector with target init");
    std::fprintf(stderr, "uke-boot-dispatch: handing PID 1 to %s (%.*s)\n",
                 android ? "Android" : "Linux", static_cast<int>(profile.id.size()), profile.id.data());

    require(close_range(3, ~0u, 0) == 0, "close selector file descriptors");
    sigset_t signals;
    require(sigemptyset(&signals) == 0 && sigprocmask(SIG_SETMASK, &signals, nullptr) == 0,
            "reset selector signal mask");
    umask(022);
    char executable[] = "/init";
    char path[] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin";
    char* const args[]{executable, nullptr};
    char* const environment[]{path, nullptr};
    execve(executable, args, environment);
    require(false, "exec target init");
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (getpid() == 1) {
            dispatch();
            return 1;
        }
        const std::string_view command = argc > 1 ? argv[1] : "";
        if (command == "probe" || command == "prepare") {
            systemd_android(argc, argv);
            return 0;
        }
        if ((argc == 4 && command == "--check-android-avb-policy") ||
            (argc == 6 && command == "--check-android-avb-handoff")) {
            constexpr int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
            const File root{open(argv[2], flags)};
            const File child{open(argv[3], flags)};
            for (int fd : {root.fd, child.fd}) {
                struct stat info {};
                require(fd >= 0 && fstat(fd, &info) == 0, "open Android AVB input");
                if (!S_ISREG(info.st_mode)) throw std::runtime_error("expected a regular AVB image");
                if (argc == 4) check_avb_policy(fd);
            }
            if (argc == 6)
                check_avb_handoff(root.fd, child.fd, read_boot_parameter_file(argv[4]),
                                  read_boot_parameter_file(argv[5]));
            return 0;
        }
        if (argc == 5 && (command == "--verify-systemd-android" || command == "--verify-dualboot-android")) {
            const auto text = read_manifest(argv[2]);
            const auto manifest = systemd_manifest(text);
            const File avb{open(argv[4], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
            struct stat info {};
            require(avb.fd >= 0 && fstat(avb.fd, &info) == 0, "open verified child vbmeta image");
            if (!S_ISREG(info.st_mode) || info.st_size != static_cast<off_t>(manifest.vbmeta_bytes))
                throw std::runtime_error("unexpected Android vbmeta_system file size");
            verify_vbmeta(avb.fd, manifest);
            const auto archive = uke::boot::load_payload(argv[3], manifest.payload);
            systemd_android_entries(archive, command == "--verify-dualboot-android");
            return 0;
        }
#ifdef UKE_BOOT_DISPATCH_VM_FIXTURE
        if (argc == 5 && command == "--stage-android-fixture") {
            const auto text = read_manifest(argv[2]);
            const auto manifest = systemd_manifest(text);
            const auto archive = uke::boot::load_payload(argv[3], manifest.payload);
            stage_android_root(uke::boot::inspect_archive(archive, EM_X86_64, uke::boot::Archive::android), argv[4]);
            return 0;
        }
        if (argc == 5 && command == "--check-android-super-fixture") {
            const File file{open(argv[2], O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
            struct stat info{};
            require(file.fd >= 0 && fstat(file.fd, &info) == 0, "read Android super fixture");
            if (!S_ISREG(info.st_mode) || info.st_size <= 0 || info.st_size % 512)
                throw std::runtime_error("expected a raw super fixture");
            const auto fstab = read_boot_parameter_file(argv[4]);
            check_android_super(file.fd, info.st_size / 512, argv[3], check_dualboot_fstab(fstab));
            return 0;
        }
        if (argc == 4 && command == "--check-android-slot-fixture") {
            std::puts(android_slot(argv[2], argv[3]).c_str());
            return 0;
        }
        if (argc == 5 && command == "--check-android-partitions-fixture") {
            SharedPartitions partitions;
            if (!find_partitions(argv[2], shared_labels(argv[3], argv[4]), partitions))
                throw std::runtime_error("required shared Android storage is unavailable");
            check_android_layout(partitions);
            return 0;
        }
        if (argc == 3 && command == "--check-shared-handoff-fixture") {
            check_shared_handoff(argv[2]);
            return 0;
        }
#endif
        if (argc == 6 && (command == "--inspect-android" || command == "--android-trailer-offset")) {
            const auto archive = uke::boot::load_payload(argv[2], payload_info(argv[3], argv[4], argv[5]));
            std::size_t offset = 0;
            const auto entries = uke::boot::inspect_archive(archive, EM_AARCH64, uke::boot::Archive::android,
                                                             &offset);
            if (command == "--android-trailer-offset")
                std::printf("%zu\n", offset);
            else
                std::printf("%zu AArch64 payload entries\n", entries.size());
            return 0;
        }
        if (argc == 5 && (command == "--verify" || command == "--verify-aarch64")) {
            const auto machine = static_cast<std::uint16_t>(command == "--verify-aarch64" ? EM_AARCH64 : payload_machine);
            const auto text = read_manifest(argv[2]);
            const auto manifest = parse_manifest(text);
            uke::boot::inspect_archive(uke::boot::load_payload(argv[3], manifest.linux_profile.payload),
                                       machine, uke::boot::Archive::linux);
            uke::boot::inspect_archive(uke::boot::load_payload(argv[4], manifest.android_profile.payload),
                                       machine, uke::boot::Archive::android);
            return 0;
        }
        if (argc == 6 && command == "--check-android-storage") {
            AndroidPartitions partitions;
            if (!find_partitions(argv[2], android_partition_labels, partitions))
                throw std::runtime_error(missing_android_partitions);
            check_android_layout(partitions);
            const File linux{open(argv[3], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
            const File userdata{open(argv[4], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
            const File metadata{open(argv[5], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
            require(linux.fd >= 0 && userdata.fd >= 0 && metadata.fd >= 0, "open storage inputs read-only");
            check_android_filesystems(linux.fd, userdata.fd, metadata.fd);
            return 0;
        }
        std::fprintf(stderr, "Usage: %s --verify|--verify-aarch64 MANIFEST LINUX_PAYLOAD ANDROID_PAYLOAD\n"
                             "       %s --inspect-android|--android-trailer-offset PAYLOAD GZIP_BYTES ARCHIVE_BYTES SHA256\n"
                             "       %s --check-android-storage SYSFS LINUX USERDATA METADATA\n"
                             "       %s --check-android-avb-policy VBMETA VBMETA_SYSTEM\n"
                             "       %s --verify-systemd-android|--verify-dualboot-android MANIFEST ANDROID_PAYLOAD VBMETA_SYSTEM\n",
                     argv[0], argv[0], argv[0], argv[0], argv[0]);
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "uke-boot-dispatch: %s\n", error.what());
        return 1;
    }
}
