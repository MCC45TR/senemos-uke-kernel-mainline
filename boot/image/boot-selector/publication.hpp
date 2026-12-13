// SPDX-License-Identifier: MIT
#pragma once

#include "state.hpp"

#include <fcntl.h>
#include <cstdio>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace uke::boot_selector {

inline constexpr char runtime_directory[] = "/run/uke-boot-selector";
inline constexpr char runtime_schema[] = "uke-boot-selector-v1";

struct Descriptor {
    int fd;
    explicit Descriptor(int handle) : fd(handle) {
        if (fd < 0) throw std::runtime_error("Cannot open boot selector publication");
    }
    ~Descriptor() { close(fd); }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
};

inline void check_publication(int fd, bool directory) {
    struct stat info{};
    if (fstat(fd, &info) < 0 || info.st_uid != 0 || (info.st_mode & 0022) ||
        (directory ? !S_ISDIR(info.st_mode) : (!S_ISREG(info.st_mode) || info.st_nlink != 1 || info.st_size > 512)))
        throw std::runtime_error("Unsafe boot selector publication");
}

inline const char *os_name(Target target) {
    if (target == Target::fedora) return "fedora";
    if (target == Target::android) return "android";
    return "none";
}

inline std::string status_text(std::string_view partuuid, std::string_view boot_id, const State &state) {
    std::string text(runtime_schema);
    text += '\n';
    text += partuuid;
    text += '\n';
    text += boot_id;
    text += '\n';
    text += state.mode == Mode::menu ? "menu\n" : "cover\n";
    text += std::string(os_name(state.preferred)) + '\n';
    text += std::to_string(state.timeout) + '\n';
    text += state.remember ? "1\n" : "0\n";
    text += std::string(os_name(state.cover_closed)) + '\n';
    text += std::to_string(state.generation) + '\n';
    return text;
}

inline std::string active_partition(std::string_view text, std::string_view boot_id) {
    const std::string header = std::string(runtime_schema) + '\n';
    if (text.size() > 512 || text.substr(0, header.size()) != header)
        throw std::runtime_error("No verified shared boot is active");
    text.remove_prefix(header.size());
    const auto separator = text.find('\n');
    if (separator != 36) throw std::runtime_error("Missing active boot selector PARTUUID");
    const std::string id(text.substr(0, separator));
    text.remove_prefix(separator + 1);
    if (text.substr(0, boot_id.size()) != boot_id || text.size() <= boot_id.size() || text[boot_id.size()] != '\n')
        throw std::runtime_error("Boot selector publication belongs to another boot");
    return id;
}

inline std::string read_status(int directory) {
    check_publication(directory, true);
    Descriptor file(openat(directory, "status", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    check_publication(file.fd, false);
    std::array<char, 513> data{};
    std::size_t size = 0;
    for (;;) {
        const auto count = read(file.fd, data.data() + size, data.size() - size);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw std::runtime_error("Cannot read boot selector publication");
        if (count == 0) return {data.data(), size};
        size += static_cast<std::size_t>(count);
        if (size == data.size()) throw std::runtime_error("Oversized boot selector publication");
    }
}

inline void write_status(int directory, std::string_view text, bool durable = false) {
    check_publication(directory, true);
    // Publication is serialized by the exclusive state partition lock.
    if (unlinkat(directory, "status.new", 0) < 0 && errno != ENOENT)
        throw std::runtime_error("Cannot recover interrupted boot selector publication");
    Descriptor file(openat(directory, "status.new", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644));
    try {
        // The initramfs and the privilege broker can both set a restrictive umask.
        if (fchmod(file.fd, 0644) < 0) throw std::runtime_error("Cannot set boot selector status mode");
        while (!text.empty()) {
            const auto count = write(file.fd, text.data(), text.size());
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw std::runtime_error("Cannot write boot selector publication");
            text.remove_prefix(static_cast<std::size_t>(count));
        }
        if (durable && fdatasync(file.fd) < 0) throw std::runtime_error("Cannot sync Fedora boot observation");
        if (renameat(directory, "status.new", directory, "status") < 0)
            throw std::runtime_error("Cannot publish boot selector status");
        if (durable && fsync(directory) < 0) throw std::runtime_error("Cannot sync Fedora boot observation directory");
    } catch (...) {
        unlinkat(directory, "status.new", 0);
        throw;
    }
}

} // namespace uke::boot_selector
