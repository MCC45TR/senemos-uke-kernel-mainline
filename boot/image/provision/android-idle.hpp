// SPDX-License-Identifier: MIT
#pragma once

#include "gpt-packet.hpp"
#include "provision-device.hpp"

#include <dirent.h>
#include <memory>

namespace uke::provision {

struct Extent {
    std::uint64_t offset, size;
};

inline Extent android_extent(const Packet &packet, std::string_view name, std::uint64_t bytes) {
    const auto header = check_snapshot(packet.stock, packet.disk);
    Extent found{};
    for (unsigned i = 0; i < header.entries; ++i) {
        const auto entry = entry_at(packet.stock, i);
        if (!has_name(entry, name)) continue;
        const auto first = entry_value(entry, 32), last = entry_value(entry, 40);
        require(found.size == 0 && first <= last && last < packet.disk.end(),
                "Android partition is out of bounds or duplicated");
        found = {first * packet.disk.sector, (last - first + 1) * packet.disk.sector};
    }
    require(found.size == bytes, "Android partition has an unexpected size");
    return found;
}

inline bool idle_misc(const Bytes &command, const Bytes &merge) {
    return command.size() == 32 && command.front() == 0 && merge.size() == 64 &&
           merge[0] == 2 && little(merge, 1, 4) == 0x56740ab0 && merge[5] == 0 &&
           merge[6] <= 1 && std::all_of(merge.begin() + 7, merge.end(), [](auto byte) { return byte == 0; });
}

inline bool clean_f2fs_checkpoint(std::string_view value) {
    unsigned flags{};
    const auto result = std::from_chars(value.begin(), value.end(), flags, 16);
    constexpr unsigned clean = 0x0001;
    constexpr unsigned dirty_or_disabled = 0x0002 | 0x0008 | 0x0010 | 0x1000 | 0x2000;
    return result.ec == std::errc{} && result.ptr == value.end() &&
           (flags & clean) != 0 && (flags & dirty_or_disabled) == 0;
}

inline void verify_misc(int fd, Extent misc) {
    const auto command = read_at(fd, misc.offset, 32);
    const auto merge = read_at(fd, misc.offset + 32 * 1024, 64);
    require(idle_misc(command, merge), "Android recovery or Virtual A/B update state is not idle");
    require(command == read_at(fd, misc.offset, command.size()) &&
            merge == read_at(fd, misc.offset + 32 * 1024, merge.size()),
            "Android misc changed during verification");
}

inline std::vector<std::string> directory_entries(int fd) {
    const auto clone = openat(fd, ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    require(clone >= 0, "Cannot reopen the Android OTA directory");
    auto *raw = fdopendir(clone);
    if (!raw) close(clone);
    require(raw != nullptr, "Cannot inspect the Android OTA directory");
    const std::unique_ptr<DIR, int (*)(DIR *)> dir(raw, closedir);
    std::vector<std::string> names;
    while (true) {
        errno = 0;
        const auto *entry = readdir(dir.get());
        if (!entry) {
            require(errno == 0, "Cannot read the Android OTA directory");
            return names;
        }
        const std::string_view name(entry->d_name);
        if (name == "." || name == "..") continue;
        require(names.size() < 2, "Android metadata contains pending OTA entries");
        names.emplace_back(name);
    }
}

inline void verify_ota_directory(int root) {
    const auto fd = openat(root, "ota", O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0 && errno == ENOENT) return;
    const File ota(fd);
    struct stat info{};
    require(fstat(ota.fd, &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == 0,
            "Android OTA directory ownership differs");
    for (const auto &name : directory_entries(ota.fd)) {
        if (name == "state") {
            require(fstatat(ota.fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0 &&
                    S_ISREG(info.st_mode) && info.st_uid == 0 && info.st_nlink == 1 && info.st_size == 0,
                    "Android metadata reports a pending OTA state");
        } else if (name == "snapshots") {
            const File snapshots(openat(ota.fd, name.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
            require(fstat(snapshots.fd, &info) == 0 && info.st_uid == 0 && directory_entries(snapshots.fd).empty(),
                    "Android metadata contains a prepared or active snapshot");
        } else {
            throw std::runtime_error("Android metadata contains an unexpected OTA marker");
        }
    }
}

} // namespace uke::provision
