// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <openssl/sha.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>
#include <zlib.h>

namespace uke::provision {

using Bytes = std::vector<unsigned char>;
constexpr std::uint64_t max_disk = 512ULL * 1024 * 1024 * 1024;
constexpr std::uint64_t table_bytes = 128 * 128;

inline void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

inline Bytes read_at(int fd, std::uint64_t offset, std::size_t length) {
    Bytes bytes(length);
    std::size_t done = 0;
    while (done < length) {
        const auto result = pread(fd, bytes.data() + done, length - done, static_cast<off_t>(offset + done));
        if (result < 0 && errno == EINTR) continue;
        require(result > 0, "GPT source read was incomplete");
        done += static_cast<std::size_t>(result);
    }
    return bytes;
}

inline std::uint64_t little(const Bytes &bytes, unsigned at, unsigned count) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < count; ++i)
        value |= static_cast<std::uint64_t>(bytes.at(at + i)) << (8 * i);
    return value;
}

inline std::uint32_t checksum(const Bytes &bytes, unsigned count) {
    return static_cast<std::uint32_t>(crc32(0L, bytes.data(), count));
}

struct Header {
    std::uint64_t first, last;
    unsigned entries;
    std::uint32_t entries_crc;
};

inline Header check_header(Bytes header, std::uint64_t here, std::uint64_t other,
                    std::uint64_t table, std::uint64_t sector, std::uint64_t end) {
    const std::string_view magic(reinterpret_cast<const char *>(header.data()), 8);
    const auto size = static_cast<unsigned>(little(header, 12, 4));
    const auto crc = little(header, 16, 4);
    require(magic == "EFI PART" && little(header, 8, 4) == 0x10000 &&
            size >= 92 && size <= header.size() && little(header, 20, 4) == 0 &&
            little(header, 24, 8) == here && little(header, 32, 8) == other &&
            little(header, 72, 8) == table && little(header, 84, 4) == 128,
            "Unsupported GPT header geometry");
    std::fill_n(header.begin() + 16, 4, 0);
    require(checksum(header, size) == crc, "GPT header checksum differs");
    Header decoded{little(header, 40, 8), little(header, 48, 8),
                   static_cast<unsigned>(little(header, 80, 4)),
                   static_cast<std::uint32_t>(little(header, 88, 4))};
    require(decoded.first >= 2 + table_bytes / sector && decoded.first <= decoded.last &&
            decoded.last < end - table_bytes / sector &&
            decoded.entries >= 32 && decoded.entries <= 128 && decoded.entries % 32 == 0,
            "GPT metadata overlaps usable storage");
    return decoded;
}

struct Region {
    const char *name;
    std::uint64_t offset;
    Bytes bytes;
};

inline std::string digest(const Bytes &bytes) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> hash{};
    require(SHA256(bytes.data(), bytes.size(), hash.data()) != nullptr, "GPT digest failed");
    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    for (auto byte : hash) {
        output += digits[byte >> 4];
        output += digits[byte & 15U];
    }
    return output;
}

struct Geometry {
    std::uint64_t capacity;
    unsigned sector;

    std::uint64_t end() const { return capacity / sector - 1; }
    std::uint64_t backup_table() const { return end() - table_bytes / sector; }
    std::size_t snapshot_size() const { return 3 * sector + 2 * table_bytes; }
};

inline Geometry geometry(std::uint64_t capacity, unsigned sector) {
    require((sector == 512 || sector == 4096) && capacity <= max_disk &&
            capacity % sector == 0 && capacity / sector >= 128,
            "Invalid GPT source capacity");
    return {capacity, sector};
}

using Snapshot = std::array<Region, 5>;

inline Snapshot empty_snapshot(Geometry disk) {
    return {{{"protective_mbr", 0, Bytes(disk.sector)},
             {"primary_header", disk.sector, Bytes(disk.sector)},
             {"primary_table", 2 * disk.sector, Bytes(table_bytes)},
             {"backup_table", disk.backup_table() * disk.sector, Bytes(table_bytes)},
             {"backup_header", disk.end() * disk.sector, Bytes(disk.sector)}}};
}

inline Snapshot read_snapshot(int fd, Geometry disk) {
    auto snapshot = empty_snapshot(disk);
    for (auto &region : snapshot) region.bytes = read_at(fd, region.offset, region.bytes.size());
    return snapshot;
}

inline Header check_snapshot(const Snapshot &ranges, Geometry disk) {
    const auto &mbr = ranges[0].bytes;
    const auto &primary = ranges[1].bytes;
    const auto &main_entries = ranges[2].bytes;
    const auto &backup_entries = ranges[3].bytes;
    const auto &backup = ranges[4].bytes;
    require(mbr[510] == 0x55 && mbr[511] == 0xaa, "Protective MBR signature differs");
    const auto a = check_header(primary, 1, disk.end(), 2, disk.sector, disk.end());
    const auto b = check_header(backup, disk.end(), 1, disk.backup_table(), disk.sector, disk.end());
    require(a.first == b.first && a.last == b.last && a.entries == b.entries &&
            a.entries_crc == b.entries_crc &&
            std::equal(primary.begin() + 56, primary.begin() + 72, backup.begin() + 56),
            "The two GPT headers disagree");
    const unsigned entries_bytes = a.entries * 128;
    require(checksum(main_entries, entries_bytes) == a.entries_crc &&
            checksum(backup_entries, entries_bytes) == b.entries_crc &&
            std::equal(main_entries.begin(), main_entries.begin() + entries_bytes, backup_entries.begin()),
            "The two GPT tables disagree or are corrupt");
    return a;
}

inline bool matches_snapshot(int fd, const Snapshot &ranges) {
    return std::all_of(ranges.begin(), ranges.end(), [&](const auto &region) {
        return read_at(fd, region.offset, region.bytes.size()) == region.bytes;
    });
}

} // namespace uke::provision
