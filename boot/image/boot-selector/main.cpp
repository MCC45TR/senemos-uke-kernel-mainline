// SPDX-License-Identifier: MIT
#include "state.hpp"
#include "fedora-health.hpp"
#include "input.hpp"
#include "publication.hpp"
#include "screen.hpp"
#include "trial.hpp"
#include "../offline/io.hpp"

#include <cerrno>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <linux/fs.h>
#include <string_view>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace uke::boot_selector;

namespace {

struct Device {
    explicit Device(const fs::path &path, bool write)
        : fd(open(path.c_str(), (write ? O_RDWR : O_RDONLY) | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) {
        if (fd < 0) throw std::runtime_error("Cannot open boot selector state partition");
    }
    ~Device() { close(fd); }
    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;
    int fd;
};

std::string read_bounded(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::array<char, 4096> data{};
    file.read(data.data(), data.size());
    if (!file.eof() || file.bad())
        throw std::runtime_error("Boot selector identity is unavailable or oversized");
    return {data.data(), static_cast<std::size_t>(file.gcount())};
}

void check_board() {
    const auto compatible = read_bounded("/sys/firmware/devicetree/base/compatible");
    const std::string_view board("xiaomi,uke\0", sizeof("xiaomi,uke\0") - 1);
    const std::string_view soc("qcom,sm7675\0", sizeof("qcom,sm7675\0") - 1);
    const auto soc_pos = compatible.find(soc, board.size());
    if (compatible.compare(0, board.size(), board) != 0 || soc_pos == std::string::npos ||
        compatible[soc_pos - 1] != '\0')
        throw std::runtime_error("POCO Pad X1 platform identity is required");
}

std::string uuid_text(const InstallId &id) {
    if (id == InstallId{}) return "-";
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned i = 0; i < id.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) result += '-';
        result += digits[id[i] >> 4];
        result += digits[id[i] & 15U];
    }
    return result;
}

InstallId new_epoch() {
    InstallId epoch{};
    ssize_t size;
    do { size = getrandom(epoch.data(), epoch.size(), GRND_NONBLOCK); } while (size < 0 && errno == EINTR);
    if (size != static_cast<ssize_t>(epoch.size()) || epoch == InstallId{})
        throw std::runtime_error("Cannot generate a new boot installation identity");
    return epoch;
}

void check_device(int fd, bool write) {
    struct stat info{};
    std::uint64_t size = 0;
    if (fstat(fd, &info) < 0 || !S_ISBLK(info.st_mode) ||
        ioctl(fd, BLKGETSIZE64, &size) < 0 || size != partition_bytes)
        throw std::runtime_error("A 4 MiB block partition is required");
    const auto id = std::to_string(major(info.st_rdev)) + ":" + std::to_string(minor(info.st_rdev));
    const auto kernel_path = fs::canonical(fs::path("/sys/dev/block") / id);
    const auto name = kernel_path.string();
    if (name.rfind("/sys/devices/", 0) != 0 || name.find("/1d84000.ufshc/") == std::string::npos ||
        !fs::is_regular_file(kernel_path / "partition") ||
        read_bounded(kernel_path / "uevent").find("\nPARTNAME=uke_boot_state\n") == std::string::npos)
        throw std::runtime_error("Device is not the Uke boot state partition");
    if (flock(fd, (write ? LOCK_EX : LOCK_SH) | LOCK_NB) < 0)
        throw std::runtime_error("Boot selector state is busy");
}

const char *target_name(Target target) {
    switch (target) {
    case Target::fedora: return "fedora";
    case Target::android: return "android";
    case Target::rescue: return "rescue";
    case Target::none: return "none";
    }
    return "none";
}

Target target_argument(std::string_view text) {
    if (text == "fedora") return Target::fedora;
    if (text == "android") return Target::android;
    throw std::invalid_argument("Expected fedora or android");
}

bool flag(std::string_view text) {
    if (text == "0") return false;
    if (text == "1") return true;
    throw std::invalid_argument("Expected 0 or 1");
}

unsigned timeout_argument(std::string_view text) {
    unsigned seconds = 0;
    const auto parsed = std::from_chars(text.begin(), text.end(), seconds);
    if (parsed.ec != std::errc{} || parsed.ptr != text.end() || seconds > max_timeout)
        throw std::invalid_argument("Invalid boot selector timeout");
    return seconds;
}

std::uint64_t generation_argument(std::string_view text) {
    std::uint64_t generation = 0;
    const auto parsed = std::from_chars(text.begin(), text.end(), generation);
    if (parsed.ec != std::errc{} || parsed.ptr != text.end() || generation == 0)
        throw std::invalid_argument("Invalid boot selector generation");
    return generation;
}

std::string boot_id() {
    auto id = read_bounded("/proc/sys/kernel/random/boot_id");
    if (id.size() != 37 || id.back() != '\n') throw std::runtime_error("Boot identity is unavailable");
    id.pop_back();
    parse_id(id);
    return id;
}

bool normal_boot() {
    uke::offline::BootSignal signal;
    signal.command_line(uke::offline::read("/proc/cmdline"));
    signal.command_line(uke::offline::read("/sys/firmware/devicetree/base/chosen/bootargs"));
    signal.bootconfig(uke::offline::read("/proc/bootconfig"));
    return !signal.invalid && (signal.value.empty() || signal.value == "normal");
}

std::string partition_property(const std::string &properties, std::string_view key) {
    const std::string prefix = std::string(key) + '=';
    std::string result;
    for (std::size_t start = 0; start < properties.size();) {
        const auto end = properties.find('\n', start);
        const auto line = std::string_view(properties).substr(start, end - start);
        if (line.substr(0, prefix.size()) == prefix) {
            if (!result.empty()) throw std::runtime_error("Ambiguous Fedora root partition property");
            result = line.substr(prefix.size());
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (result.empty()) throw std::runtime_error("Missing Fedora root partition property");
    return result;
}

std::string fedora_root_partuuid() {
    const auto device = physical_fedora_root();
    const auto number = std::to_string(major(device)) + ':' + std::to_string(minor(device));
    const auto node = fs::canonical(fs::path("/sys/dev/block") / number);
    const auto path = node.string();
    if (path.rfind("/sys/devices/", 0) != 0 || path.find("/1d84000.ufshc/") == std::string::npos ||
        !fs::is_regular_file(node / "partition"))
        throw std::runtime_error("Fedora root is outside the Uke physical UFS partitions");
    const auto label = partition_property(read_bounded(node / "uevent"), "PARTNAME");
    if (label != "userdata" && label != "linux") throw std::runtime_error("Unexpected Fedora root partition label");
    if (!fedora_observation_matches(read_bounded("/proc/cmdline"), label,
                                    "/usr/libexec/senemos-uke/uke-install-profile"))
        throw std::runtime_error("Cannot confirm the running Fedora root selection");
    const auto uuid = partition_property(read_bounded("/run/udev/data/b" + number), "E:ID_PART_ENTRY_UUID");
    parse_id(uuid);
    struct stat info{};
    if (stat(("/dev/disk/by-partuuid/" + uuid).c_str(), &info) < 0 || !S_ISBLK(info.st_mode) || info.st_rdev != device)
        throw std::runtime_error("Fedora root PARTUUID does not match the mounted device");
    return uuid;
}

void record_fedora() {
    if (geteuid() != 0 || access("/etc/initrd-release", F_OK) == 0)
        throw std::runtime_error("The installed Fedora root is required");
    check_board();
    if (!normal_boot()) return;
    const auto root_id = fedora_root_partuuid();
    const auto boot = boot_id();
    const int active = open(runtime_directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (active >= 0) {
        const Descriptor runtime(active);
        const auto uuid = active_partition(read_status(runtime.fd), boot);
        const auto installation = parse_id(uuid);
        const auto link = fs::path("/dev/disk/by-partuuid") / uuid;
        const auto device_path = fs::canonical(link);
        if (device_path.parent_path() != "/dev") throw std::runtime_error("Expected a native partition device");
        const Device device(device_path, true);
        check_device(device.fd, true);
        if (fs::canonical(link) != device_path || active_partition(read_status(runtime.fd), boot) != uuid)
            throw std::runtime_error("Boot selector publication changed");
        auto current = read_state(device.fd, installation);
        if (!current || current->state.registration.fedora != parse_id(root_id))
            throw std::runtime_error("The mounted Fedora root differs from the shared boot registration");
        auto state = current->state;
        if (state.remember && state.last_success != Target::fedora) {
            state.last_success = Target::fedora;
            state = save(device.fd, state);
        }
        write_status(runtime.fd, status_text(uuid, boot, state));
        return;
    }
    if (errno != ENOENT) throw std::runtime_error("Cannot inspect the shared boot publication directory");

    const Descriptor directory(open(fedora_observation_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    check_publication(directory.fd, true);
    if (flock(directory.fd, LOCK_EX | LOCK_NB) < 0)
        throw std::runtime_error("Fedora boot observation is busy");
    struct stat status{};
    std::string previous;
    if (fstatat(directory.fd, "status", &status, AT_SYMLINK_NOFOLLOW) == 0)
        previous = read_status(directory.fd);
    else if (errno != ENOENT) throw std::runtime_error("Cannot inspect previous Fedora boot observation");
    if (const auto observed = observe_fedora(previous, root_id, boot))
        write_status(directory.fd, *observed, true);
}

constexpr char usage[] =
    "uke-boot-selector inspect PARTUUID\n"
    "uke-boot-selector initialize PARTUUID\n"
    "uke-boot-selector register STATE_UUID FEDORA_UUID USERDATA_UUID SUPER_UUID RESCUE_UUID_OR_DASH\n"
    "uke-boot-selector registration STATE_UUID\n"
    "uke-boot-selector configure PARTUUID menu|cover fedora|android SECONDS REMEMBER CLOSED_TARGET\n"
    "uke-boot-selector publish PARTUUID\n"
    "uke-boot-selector configure-active GENERATION menu|cover fedora|android SECONDS REMEMBER CLOSED_TARGET\n"
    "uke-boot-selector next PARTUUID GENERATION fedora|android|cancel\n"
    "uke-boot-selector route-registered PARTUUID FEDORA_READY ANDROID_READY RESCUE_READY\n"
    "uke-boot-selector probe-confirmed PARTUUID\n"
    "uke-boot-selector normal-boot\n"
    "uke-boot-selector record-fedora\n"
    "uke-boot-selector boot-confirmed PARTUUID fedora|android\n"
    "uke-boot-selector decide PARTUUID FEDORA_READY ANDROID_READY RESCUE_READY open|closed|unknown\n"
    "uke-boot-selector choose|route PARTUUID FEDORA_READY ANDROID_READY RESCUE_READY\n"
    "uke-boot-selector trial-status STATE_UUID\n"
    "uke-boot-selector trial-seed|trial-verified|trial-accepted|trial-returned STATE_UUID COHORT\n"
    "uke-boot-selector trial-begin|trial-arm STATE_UUID RUNNING_COHORT CANDIDATE_COHORT\n"
    "uke-boot-selector trial-health STATE_UUID fedora|android COHORT\n"
    "COHORT is SLOT(a|b) RELEASE BOOT_SHA256 RECEIPT_SHA256\n";

// Ask the verified initramfs to prepare the display before mapping fb0.
// Do not hold a SimpleDRM mapping across native display takeover.
void prepare_menu() {
    if (access("/etc/initrd-release", R_OK) || access("/etc/uke-shared-boot.profile", R_OK))
        return;
    const auto child = fork();
    if (child == 0) {
        if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0) _exit(126);
        execl("/usr/libexec/uke-shared-boot", "uke-shared-boot", "--prepare-menu",
              static_cast<char *>(nullptr));
        _exit(127);
    }
    int status = 0;
    if (child > 0) {
        while (waitpid(child, &status, 0) < 0) {
            if (errno != EINTR) return;
        }
        if (WIFEXITED(status) && !WEXITSTATUS(status)) return;
    }
    std::cerr << "Boot menu will use the available display and controls\n";
}

Selection choose(const Layout &layout, const State &state, bool registered) {
    auto choice = select(layout, state, std::nullopt);
    if (!layout.fedora || !layout.android) return choice;
    Controls controls(false);
    if (state.mode == Mode::cover) choice = select(layout, state, Controls(true).lid());
    if (!choice.menu && controls.menu_held()) choice = {choice.target, true, State{}.timeout};
    if (!choice.menu) return choice;
    if (registered) prepare_menu();
    Screen screen;
    if (!screen.ready()) return {choice.target, false, 0};
    controls.attach_touch(screen.layout());
    if (!controls.keys_ready()) return {choice.target, false, 0};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(choice.timeout);
    unsigned shown = 0;
    auto shown_target = Target::none;
    for (;;) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) break;
        const auto seconds = static_cast<unsigned>((remaining + 999) / 1000);
        if (seconds != shown || shown_target != choice.target) {
            screen.show(choice.target, seconds);
            shown = seconds;
            shown_target = choice.target;
        }
        const auto event = controls.wait(static_cast<unsigned>(remaining - ((seconds - 1) * 1000)));
        if (event == Controls::Event::confirm || event == Controls::Event::unavailable) break;
        if (event == Controls::Event::android || event == Controls::Event::fedora) {
            choice.target = event == Controls::Event::android ? Target::android : Target::fedora;
            break;
        }
        if (event == Controls::Event::move) choice.target = choice.target == Target::fedora ? Target::android : Target::fedora;
    }
    return choice;
}

int print_choice(const Selection &choice, bool route) {
    if (route) std::cout << target_name(choice.target) << '\n';
    else std::cout << "{\"target\":\"" << target_name(choice.target)
                   << "\",\"menu\":" << (choice.menu ? "true" : "false")
                   << ",\"timeout\":" << choice.timeout << "}\n";
    return choice.target == Target::none ? 3 : 0;
}

void print_state(const State &state) {
    std::cout << "{\"schema\":1,\"generation\":" << state.generation
              << ",\"mode\":\"" << (state.mode == Mode::menu ? "menu" : "cover")
              << "\",\"preferred\":\"" << target_name(state.preferred)
              << "\",\"last_success\":\"" << target_name(state.last_success)
              << "\",\"cover_closed\":\"" << target_name(state.cover_closed)
              << "\",\"timeout\":" << state.timeout
              << ",\"probes\":" << state.probes
              << ",\"remember\":" << (state.remember ? "true" : "false") << "}\n";
}

ab::Digest digest_argument(std::string_view text) {
    if (text.size() != 64) throw std::invalid_argument("Expected a SHA-256 digest");
    ab::Digest digest{};
    for (unsigned i = 0; i < digest.size(); ++i)
        digest[i] = static_cast<std::uint8_t>((hex(text[2 * i]) << 4) | hex(text[2 * i + 1]));
    return digest;
}

ab::Cohort cohort_arguments(char **arguments) {
    const std::string_view slot(arguments[0]);
    const ab::Cohort result{slot == "a" ? ab::Slot::a : slot == "b" ? ab::Slot::b : ab::Slot::none,
        arguments[1], digest_argument(arguments[2]), digest_argument(arguments[3])};
    if (!result.valid()) throw std::invalid_argument("Invalid shared boot cohort");
    return result;
}

ab::Cohort running_arguments(char **arguments) {
    const auto result = cohort_arguments(arguments);
    utsname kernel{};
    if (uname(&kernel) < 0 || result.release != kernel.release)
        throw std::runtime_error("Shared update observation differs from the running kernel release");
    return result;
}

std::string digest_text(const ab::Digest &digest) {
    constexpr std::string_view digits("0123456789abcdef");
    std::string text;
    text.reserve(2 * digest.size());
    for (const auto byte : digest) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

void print_cohort(const ab::Cohort &cohort) {
    if (!cohort.valid()) {
        std::cout << "null";
        return;
    }
    std::cout << "{\"slot\":\"" << (cohort.slot == ab::Slot::a ? "a" : "b")
              << "\",\"release\":\"" << cohort.release
              << "\",\"boot_sha256\":\"" << digest_text(cohort.boot)
              << "\",\"receipt_sha256\":\"" << digest_text(cohort.receipt) << "\"}";
}

const char *phase_text(ab::Phase phase) {
    switch (phase) {
    case ab::Phase::stable: return "stable";
    case ab::Phase::staging: return "staging";
    case ab::Phase::verified: return "verified";
    case ab::Phase::trial: return "trial";
    }
    throw std::runtime_error("Invalid shared update phase");
}

enum class Journal { inspect, seed, begin, verified, arm, confirm, accept, returned };

std::optional<Journal> journal_command(std::string_view command, int argc) {
    if (command == "trial-status" && argc == 3) return Journal::inspect;
    if (command == "trial-seed" && argc == 7) return Journal::seed;
    if (command == "trial-begin" && argc == 11) return Journal::begin;
    if (command == "trial-verified" && argc == 7) return Journal::verified;
    if (command == "trial-arm" && argc == 11) return Journal::arm;
    if (command == "trial-health" && argc == 8) return Journal::confirm;
    if (command == "trial-accepted" && argc == 7) return Journal::accept;
    if (command == "trial-returned" && argc == 7) return Journal::returned;
    return std::nullopt;
}

void shared_journal(int fd, Journal command, const State &state, char **arguments) {
    ab::require(state.epoch != InstallId{} && state.registration.valid(state.installation),
                "Shared trial requires a registered installation epoch");
    const auto current = ab::read(fd, state.epoch);
    bool changed = command != Journal::inspect;
    ab::Update update{};
    update.installation = state.epoch;
    if (current) update = current->update;
    if (command != Journal::seed) ab::require(current.has_value(), "No accepted shared baseline is recorded");
    switch (command) {
    case Journal::inspect: break;
    case Journal::seed:
        ab::require(!current, "Shared baseline is already provisioned");
        update.accepted = running_arguments(arguments);
        break;
    case Journal::begin:
        ab::begin(update, running_arguments(arguments), cohort_arguments(arguments + 4), parse_id(boot_id()));
        break;
    case Journal::verified:
        ab::verified(update, cohort_arguments(arguments));
        break;
    case Journal::arm:
        ab::arm(update, running_arguments(arguments), cohort_arguments(arguments + 4));
        break;
    case Journal::confirm:
        changed = ab::confirm(update, running_arguments(arguments + 1), target_argument(arguments[0]), parse_id(boot_id()));
        break;
    case Journal::accept:
        ab::accept(update, running_arguments(arguments));
        break;
    case Journal::returned:
        ab::returned(update, running_arguments(arguments), parse_id(boot_id()));
        break;
    }
    if (changed) update = ab::save(fd, update);
    std::cout << "{\"schema\":1,\"generation\":" << update.generation
              << ",\"phase\":\"" << phase_text(update.phase) << "\",\"accepted\":";
    print_cohort(update.accepted);
    std::cout << ",\"candidate\":";
    print_cohort(update.candidate);
    std::cout << ",\"failed_release\":\"" << update.failed_release
              << "\",\"fedora_healthy\":" << (update.fedora_boot != InstallId{} ? "true" : "false")
              << ",\"android_healthy\":" << (update.android_boot != InstallId{} ? "true" : "false") << "}\n";
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--help") {
            std::cout << usage;
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "normal-boot") {
            check_board();
            return normal_boot() ? 0 : 3;
        }
        if (argc == 2 && std::string_view(argv[1]) == "record-fedora") {
            record_fedora();
            return 0;
        }
        if (argc < 3) throw std::invalid_argument(usage);
        const std::string_view command(argv[1]);
        const bool preview = command == "decide" && argc == 7;
        const bool registered = command == "route-registered";
        const bool route = command == "route" || registered;
        const bool next = command == "next" && argc == 5;
        const bool interactive = (command == "choose" || route) && argc == 6;
        const bool decide = preview || interactive;
        const bool inspect = command == "inspect" && argc == 3;
        const bool initialize = command == "initialize" && argc == 3;
        const bool register_layout = command == "register" && argc == 7;
        const bool registration = command == "registration" && argc == 3;
        const bool configure = command == "configure" && argc == 8;
        const bool active = command == "configure-active" && argc == 8;
        const bool publish = command == "publish" && argc == 3;
        const bool probe = command == "probe-confirmed" && argc == 3;
        const bool confirmed = command == "boot-confirmed" && argc == 4;
        const auto journal = journal_command(command, argc);
        if (!(decide || next || inspect || initialize || register_layout || registration ||
              configure || active || publish || probe || confirmed || journal))
            throw std::invalid_argument(usage);

        Layout layout{};
        std::optional<bool> lid;
        if (decide) {
            layout = {flag(argv[3]), flag(argv[4]), flag(argv[5])};
            if (preview) {
                const std::string_view value(argv[6]);
                if (value != "unknown" && value != "closed" && value != "open")
                    throw std::invalid_argument("Expected open, closed or unknown cover state");
                if (value != "unknown") lid = value == "closed";
            }
            // Existing single-OS callers need neither the state partition nor
            // evdev or display initialization.
            if (!registered && (!layout.fedora || !layout.android))
                return print_choice(select(layout, State{}, lid), route);
        }
        if (geteuid() != 0) throw std::runtime_error("Root privileges are required");
        check_board();
        const auto boot = active || publish ? boot_id() : std::string{};
        if (publish && mkdir(runtime_directory, 0755) < 0 && errno != EEXIST)
            throw std::runtime_error("Cannot create the boot selector runtime directory");
        const std::optional<Descriptor> runtime(active || publish ?
            std::optional<Descriptor>(std::in_place, open(runtime_directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) :
            std::nullopt);
        const auto partuuid = active ? active_partition(read_status(runtime->fd), boot) : std::string(argv[2]);
        const auto installation = parse_id(partuuid);
        const bool write = registered || !(decide || inspect || registration || journal == Journal::inspect);
        const auto link = fs::path("/dev/disk/by-partuuid") / partuuid;
        const auto device_path = fs::canonical(link);
        if (device_path.parent_path() != "/dev")
            throw std::runtime_error("Expected a native partition device");
        const Device device(device_path, write);
        check_device(device.fd, write);
        if (fs::canonical(link) != device_path) throw std::runtime_error("Boot selector partition identity changed");
        const auto current = read_state(device.fd, installation);
        State state{};
        state.installation = installation;
        if (current) state = current->state;
        if (registered || next) {
            if (!current || !state.registration.valid(installation) || !normal_boot())
                throw std::runtime_error("A registered normal boot is required");
            utsname kernel{};
            if (uname(&kernel) < 0) throw std::runtime_error("Cannot read the running release");
            if (next) {
                const auto target = std::string_view(argv[4]) == "cancel" ? Target::none : target_argument(argv[4]);
                ab::set_request(device.fd, state, generation_argument(argv[3]), target, kernel.release);
                std::cout << target_name(target) << '\n';
                return 0;
            }
            if (const auto target = ab::take_request(device.fd, state, layout, kernel.release))
                return print_choice({*target, false, 0}, true);
        }
        if (decide) return print_choice(interactive ? choose(layout, state, registered) : select(layout, state, lid), route);
        if (!initialize && !register_layout && !current)
            throw std::runtime_error("Boot selector state needs initialization");
        if (journal) {
            shared_journal(device.fd, *journal, state, argv + 3);
            return 0;
        }
        if ((registration || publish || probe) && !state.registration.valid(installation))
            throw std::runtime_error("Boot selector state has no usable layout registration");
        if (registration) {
            const auto &layout_ids = state.registration;
            std::cout << uuid_text(layout_ids.fedora) << ' ' << uuid_text(layout_ids.userdata) << ' '
                      << uuid_text(layout_ids.super) << ' ' << uuid_text(layout_ids.rescue) << '\n';
            return 0;
        }
        if (initialize || register_layout) {
            State fresh{};
            fresh.installation = state.installation;
            fresh.generation = state.generation;
            if (register_layout) {
                fresh.registration = {parse_id(argv[3]), parse_id(argv[4]), parse_id(argv[5]),
                    std::string_view(argv[6]) == "-" ? InstallId{} : parse_id(argv[6])};
                if (!fresh.registration.valid(installation))
                    throw std::invalid_argument("Shared boot partitions must have distinct PARTUUIDs");
                fresh.epoch = new_epoch();
            }
            state = save(device.fd, fresh);
        }
        if (configure || active) {
            if (active && (active_partition(read_status(runtime->fd), boot) != partuuid ||
                state.generation != generation_argument(argv[2]))) {
                throw std::runtime_error("Boot selector settings changed. Reload the current settings and try again.");
            }
            const std::string_view mode(argv[3]);
            if (mode != "menu" && mode != "cover") throw std::invalid_argument("Expected menu or cover mode");
            state.mode = mode == "menu" ? Mode::menu : Mode::cover;
            state.preferred = target_argument(argv[4]);
            state.timeout = timeout_argument(argv[5]);
            state.remember = flag(argv[6]);
            state.cover_closed = target_argument(argv[7]);
            state = save(device.fd, state);
        }
        if (probe && state.probes < probe_limit) {
            ++state.probes;
            state = save(device.fd, state);
        }
        if (confirmed) {
            const auto booted = target_argument(argv[3]);
            if (state.remember && booted != state.last_success) {
                state.last_success = booted;
                state = save(device.fd, state);
            }
        }
        if (active || publish) {
            check_publication(runtime->fd, true);
            if (fchmod(runtime->fd, 0755) < 0) throw std::runtime_error("Cannot expose boot selector status");
            write_status(runtime->fd, status_text(partuuid, boot, state));
        }
        print_state(state);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
