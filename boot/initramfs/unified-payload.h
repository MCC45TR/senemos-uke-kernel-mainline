/* SPDX-License-Identifier: MIT */
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uke::boot {

inline constexpr std::size_t max_compressed_bytes = 64 * 1024 * 1024;
inline constexpr std::size_t max_archive_bytes = 128 * 1024 * 1024;

struct Payload {
    std::size_t compressed_bytes;
    std::size_t archive_bytes;
    std::string_view sha256;
};

struct Entry {
    std::string_view path;
    std::span<const unsigned char> contents;
    std::uint32_t inode;
    std::uint32_t mode;
    std::uint32_t uid;
    std::uint32_t gid;
    std::uint32_t links;
    std::uint32_t mtime;
    std::uint32_t dev_major;
    std::uint32_t dev_minor;
    std::uint32_t rdev_major;
    std::uint32_t rdev_minor;
    std::string_view link_source;
};

enum class Archive { linux, android };

std::string payload_sha256(std::span<const unsigned char> bytes);
void verify_payload(const char* path, const Payload& expected);
// Entry views remain valid while the caller keeps the archive buffer alive.
std::vector<unsigned char> load_payload(const char* path, const Payload& expected);
std::vector<Entry> inspect_archive(std::span<const unsigned char> archive, std::uint16_t machine,
                                   Archive kind, std::size_t* trailer_offset = nullptr);

} // namespace uke::boot
