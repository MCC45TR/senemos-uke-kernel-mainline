// SPDX-License-Identifier: MIT
// The PC can send one reviewed transaction to the dedicated installation initramfs.
#include "android-idle.hpp"

#include <chrono>
#include <iostream>
#include <linux/loop.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/mount.h>

namespace {
using namespace uke::provision;
using Clock = std::chrono::steady_clock;

struct SerialRequest {
    std::string sha;
    Packet packet;
    bool resume;
};

class SerialInput {
public:
    std::string line(std::size_t bound) {
        std::string result;
        for (char c;;) {
            read_exact(&c, 1);
            if (c == '\n') return result;
            require(result.size() < bound && c >= ' ' && c <= '~', "Invalid serial command");
            result += c;
        }
    }

    void read_exact(void *buffer, std::size_t length) {
        auto *out = static_cast<char *>(buffer);
        while (length > 0) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
            require(remaining.count() > 0, "Serial command timed out");
            pollfd event{STDIN_FILENO, POLLIN, 0};
            const auto ready = poll(&event, 1, static_cast<int>(remaining.count()));
            if (ready < 0 && errno == EINTR) continue;
            require(ready > 0 && (event.revents & POLLIN) != 0, "Serial command disconnected or timed out");
            const auto count = read(STDIN_FILENO, out, length);
            if (count < 0 && errno == EINTR) continue;
            require(count > 0, "Serial request was incomplete");
            out += count;
            length -= static_cast<std::size_t>(count);
        }
    }

private:
    Clock::time_point deadline = Clock::now() + std::chrono::minutes(3);
};

SerialRequest receive_packet() {
    SerialInput input;
    const auto command = input.line(100);
    std::string_view header(command);
    const auto method = token(header, ' ');
    require((method == "APPLY" || method == "RESUME") && token(header, ' ') == "GPT1",
            "Unknown serial transaction command");
    const std::string sha(token(header, ' '));
    require(valid_digest(sha), "Invalid serial transaction digest");
    const auto length = number(header);
    require(length > 0 && length <= max_packet_size, "Invalid serial transaction size");
    const auto phrase = input.line(16);
    Bytes bytes(static_cast<std::size_t>(length));
    input.read_exact(bytes.data(), bytes.size());
    return {sha, parse_packet(bytes, sha, phrase), method == "RESUME"};
}

class MetadataMount {
public:
    MetadataMount(const fs::path &source, const char *type, const char *options)
        : path(mkdtemp(directory)) {
        require(path != nullptr, "Cannot create the private Android metadata mountpoint");
        if (mount(source.c_str(), path, type, MS_RDONLY | MS_NODEV | MS_NOEXEC | MS_NOSUID, options) == 0)
            return;
        rmdir(path);
        throw std::runtime_error("Android metadata cannot be mounted read-only without replay");
    }
    ~MetadataMount() {
        umount2(path, MNT_DETACH);
        rmdir(path);
    }
    MetadataMount(const MetadataMount &) = delete;
    MetadataMount &operator=(const MetadataMount &) = delete;

    char directory[sizeof("/run/uke-gpt-metadata.XXXXXX")] = "/run/uke-gpt-metadata.XXXXXX";
    const char *const path;
};

void copy_metadata(int disk, int copy, Extent metadata) {
    for (std::uint64_t offset = 0; offset < metadata.size;) {
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(256 * 1024, metadata.size - offset));
        const auto bytes = read_at(disk, metadata.offset + offset, count);
        std::size_t written = 0;
        while (written < bytes.size()) {
            const auto result = write(copy, bytes.data() + written, bytes.size() - written);
            if (result < 0 && errno == EINTR) continue;
            require(result > 0, "Android metadata copy was incomplete");
            written += static_cast<std::size_t>(result);
        }
        offset += bytes.size();
    }
    require(fcntl(copy, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL) == 0,
            "Cannot make the Android metadata copy immutable");
}

void verify_checkpoint(const fs::path &loop) {
    const auto text = uke::offline::read((fs::path("/sys/fs/f2fs") / loop.filename() / "stat/cp_status").string(), 32);
    require(clean_f2fs_checkpoint(uke::offline::trim(text)),
            "Android metadata F2FS checkpoint is dirty or cannot be verified");
}

void verify_metadata(int disk, Extent extent) {
    const auto swaps = uke::offline::read("/proc/swaps");
    const auto newline = swaps.find('\n');
    require(newline != std::string::npos && swaps.rfind("Filename", 0) == 0 &&
            uke::offline::trim(std::string_view(swaps).substr(newline)).empty(),
            "The provisioning environment must not have disk swap enabled");
    const File archive(memfd_create("uke-android-metadata", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    copy_metadata(disk, archive.fd, extent);
    const auto super = read_at(archive.fd, 1024, 1024);
    const bool f2fs = little(super, 0, 4) == 0xf2f52010;
    require(f2fs || (little(super, 0x38, 2) == 0xef53 && little(super, 0x3a, 2) == 1 &&
                    (little(super, 0x60, 4) & 0x04) == 0),
            "Unknown or unclean Android metadata filesystem");

    const File control("/dev/loop-control", O_RDWR);
    const auto index = ioctl(control.fd, LOOP_CTL_GET_FREE);
    require(index >= 0, "No loop device is available for the Android state check");
    const auto device = fs::path("/dev") / ("loop" + std::to_string(index));
    const File loop(device);
    loop_config configuration{};
    configuration.fd = static_cast<__u32>(archive.fd);
    configuration.info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
    require(ioctl(loop.fd, LOOP_CONFIGURE, &configuration) == 0,
            "Cannot attach the read-only Android metadata copy");
    const MetadataMount mount(device, f2fs ? "f2fs" : "ext4", f2fs ? "norecovery" : "noload");
    if (f2fs) verify_checkpoint(device);
    const File root(mount.path, O_RDONLY | O_DIRECTORY);
    verify_ota_directory(root.fd);
}

void apply(const SerialRequest &request) {
    const auto &packet = request.packet;
    require(packet.unit != "-", "The GPT transaction needs a captured UFS unit identity");
    check_transition(packet.stock, packet.before, packet.target, packet.disk, packet.action);
    const auto misc = android_extent(packet, "misc", 4 * mib);
    const auto metadata = android_extent(packet, "metadata", 64 * mib);
    const auto parent = userdata_lun();
    const File disk(fs::path("/dev") / parent.filename(), O_RDWR | O_EXCL);
    const auto device = verify_lun(disk.fd, parent);
    int read_only = 1;
    require(ioctl(disk.fd, BLKROGET, &read_only) == 0 && !read_only &&
            device.capacity == packet.disk.capacity && device.sector == packet.disk.sector &&
            ufs_unit(parent) == packet.unit, "This UFS does not match the reviewed GPT transaction");

    verify_preimage(disk.fd, packet.before, packet.target, device, request.resume);
    verify_misc(disk.fd, misc);
    verify_metadata(disk.fd, metadata);
    verify_misc(disk.fd, misc);
    commit_gpt(disk.fd, packet.stock, packet.before, packet.target, device, packet.action, request.resume);
}

} // namespace

int main() {
    try {
        verify_profile("senemos.boot=provision-write-v1", true);
        raw_serial();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    try {
        const auto request = receive_packet();
        apply(request);
        std::cout << "OK GPT1 " << request.sha << std::endl;
        return std::cout ? 0 : 1;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        std::cout << "ERR GPT1 " << error.what() << std::endl;
        return 1;
    }
}
