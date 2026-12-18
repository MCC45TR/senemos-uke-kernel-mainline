// SPDX-License-Identifier: MIT
// PC side of the offline Fedora transfer. Only read a private captured packet.
#pragma once

#include "../../boot/image/provision/gpt-packet.hpp"
#include <fcntl.h>
#include <sys/stat.h>

namespace uke::transfer {
struct BackupRequest {
    std::uint64_t bytes;
    std::string snapshot;
};

inline BackupRequest backup_request(const char *path, std::string_view pin) {
    using namespace uke::provision;
    struct stat initial{};
    require(lstat(path, &initial) == 0 && S_ISREG(initial.st_mode), "Expected a private GPT capture");
    struct Input {
        int fd;
        ~Input() { if (fd >= 0) close(fd); }
    } input{open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY)};
    struct stat st{};
    require(input.fd >= 0 && fstat(input.fd, &st) == 0 && S_ISREG(st.st_mode) &&
            initial.st_dev == st.st_dev && initial.st_ino == st.st_ino &&
            st.st_uid == geteuid() && st.st_nlink == 1 &&
            ((st.st_mode & 07777) == 0400 || (st.st_mode & 07777) == 0600) &&
            st.st_size > 0 && st.st_size <= 48 * 1024, "Expected a private GPT capture");
    const auto capture = read_at(input.fd, 0, static_cast<std::size_t>(st.st_size));
    require(valid_digest(pin) && digest(capture) == pin, "GPT capture digest mismatch");
    std::string_view text(reinterpret_cast<const char *>(capture.data()), capture.size());
    require(token(text, '\n') == "UKE-GPT-CAPTURE 1" && token(text, ' ') == "4096",
            "Expected a 4K Uke GPT capture");
    const auto capacity = token(text, ' ');
    const auto disk = geometry(number(capacity), 4096);
    const auto unit = token(text, '\n');
    require(capacity == std::to_string(disk.capacity) && (unit == "-" || valid_digest(unit)),
            "Invalid GPT capture identity");

    auto ranges = empty_snapshot(disk);
    std::array<std::string_view, 5> hashes{};
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto &r = ranges[i];
        require(token(text, ' ') == r.name && token(text, ' ') == std::to_string(r.offset) &&
                token(text, ' ') == std::to_string(r.bytes.size()), "Unexpected GPT capture range");
        hashes[i] = token(text, '\n');
    }
    require(text.size() == disk.snapshot_size(), "Unexpected GPT payload length");
    // fedora-source hashes only the five raw regions, including the reserved
    // table bytes. The pin for the entire capture also covers its text header.
    const auto snapshot = digest(Bytes(text.begin(), text.end()));
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        auto &bytes = ranges[i].bytes;
        std::copy_n(text.begin(), bytes.size(), bytes.begin());
        text.remove_prefix(bytes.size());
        require(digest(bytes) == hashes[i], "GPT region digest mismatch");
    }
    const auto header = check_snapshot(ranges, disk);
    check_entries(ranges, header, disk);
    std::uint64_t userdata = 0;
    unsigned misc = 0, metadata = 0, super = 0;
    for (unsigned i = 0; i < header.entries; ++i) {
        const auto e = entry_at(ranges, i);
        if (e == Entry{}) continue;
        const auto bytes = (entry_value(e, 40) - entry_value(e, 32) + 1) * disk.sector;
        require(!has_name(e, "linux") && !has_name(e, "uke_boot_state"), "Already split GPT");
        if (has_name(e, "userdata")) {
            require(!userdata, "Duplicate userdata");
            userdata = bytes;
        }
        if (has_name(e, "misc")) require(++misc == 1 && bytes == 4 * mib, "Unexpected misc");
        if (has_name(e, "metadata")) require(++metadata == 1 && bytes == 64 * mib, "Unexpected metadata");
        if (has_name(e, "super")) require(++super == 1 && bytes == 11274289152ULL, "Unexpected super");
    }
    require(userdata && misc && metadata && super, "Missing Fedora backup partition");
    return {userdata, snapshot};
}
} // namespace uke::transfer
