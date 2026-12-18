// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include <map>
#include <set>

namespace uke::lp {

using Bytes = std::vector<unsigned char>;
inline void require(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

// Android 17 system/fs/fs_mgr/liblp/include/liblp/metadata_format.h.
// Uke uses one physical super partition with separate metadata for slots A/B.
struct SuperExtent {
    std::uint64_t offset, size;
    bool zero;
};

struct SuperLayout {
    struct Region { const char *name; std::uint64_t offset; Bytes bytes; };
    std::vector<Region> metadata;
    std::map<std::string, unsigned> attributes;
    std::map<std::string, std::vector<SuperExtent>> partitions;

    template<class Read>
    bool unchanged(int fd, Read read_at) const {
        return std::all_of(metadata.begin(), metadata.end(), [fd, read_at](const auto &part) {
            return read_at(fd, part.offset, part.bytes.size()) == part.bytes;
        });
    }
};

template<class Hash>
inline void check_super_checksum(Bytes data, std::size_t at, const Bytes &source, bool embedded, Hash sha256) {
    constexpr std::size_t size = 32;
    require(at <= source.size() && size <= source.size() - at, "Missing Android super metadata checksum");
    if (embedded) {
        require(at <= data.size() && size <= data.size() - at, "Invalid Android super metadata checksum offset");
        for (std::size_t i = at; i < at + size; ++i) data.at(i) = 0;
    }
    std::array<unsigned char, size> calculated{};
    require(sha256(data.data(), data.size(), calculated.data()) &&
            std::equal(calculated.begin(), calculated.end(), source.begin() + at),
            "Android super metadata checksum differs");
}

inline std::string super_name(const Bytes &table, std::size_t at) {
    const auto first = table.begin() + at;
    const auto limit = first + 36;
    const auto end = std::find(first, limit, 0);
    require(end != first && std::all_of(end, limit, [](auto byte) { return byte == 0; }) &&
            std::all_of(first, end, [](auto byte) {
                return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                       (byte >= '0' && byte <= '9') || byte == '_';
            }), "Invalid Android super partition name");
    return {first, end};
}

// The capture helper uses OpenSSL. The boot dispatcher already links libsodium.
template<class Read, class Hash>
inline SuperLayout read_super(int fd, std::uint64_t capacity, unsigned slot, Read read_at, Hash sha256) {
    constexpr std::uint64_t max_disk = 512ULL * 1024 * 1024 * 1024;
    const auto little = [](const Bytes &bytes, unsigned at, unsigned count) {
        std::uint64_t value = 0;
        for (unsigned i = 0; i < count; ++i)
            value |= static_cast<std::uint64_t>(bytes.at(at + i)) << (8 * i);
        return value;
    };
    require(capacity >= 4 * 1024 * 1024 && capacity <= max_disk && capacity % 512 == 0 && slot <= 1,
            "Invalid Android super capacity or slot");
    SuperLayout layout{};
    const auto read = [&](const char *name, std::uint64_t at, std::size_t length) {
        require(at <= capacity && length <= capacity - at, "Android super metadata exceeds capacity");
        auto bytes = read_at(fd, at, length);
        layout.metadata.push_back({name, at, bytes});
        return bytes;
    };
    const auto geometry = read("geometry", 4096, 52);
    require(geometry == read("geometry backup", 8192, 52) &&
            little(geometry, 0, 4) == 0x616c4467 && little(geometry, 4, 4) == geometry.size(),
            "Android super geometry copies differ");
    check_super_checksum(geometry, 8, geometry, true, sha256);
    const auto maximum = little(geometry, 40, 4), slots = little(geometry, 44, 4);
    const auto block = little(geometry, 48, 4);
    require(maximum >= 512 && maximum <= 1024 * 1024 && maximum % 512 == 0 &&
            (slots == 2 || slots == 3) && block == 4096, "Unsupported Android super geometry");
    const auto primary = 12288 + maximum * slot;
    const auto metadata_end = 12288 + 2 * maximum * slots;
    auto data = read("slot metadata", primary, static_cast<std::size_t>(maximum));
    auto backup = read("slot metadata backup", primary + maximum * slots, static_cast<std::size_t>(maximum));
    const auto minor = little(data, 6, 2), header = little(data, 8, 4), size = little(data, 44, 4);
    require(little(data, 0, 4) == 0x414c5030 && little(data, 4, 2) == 10 && minor <= 2 &&
            header == (minor == 2 ? 256 : 128) && size > 0 && size <= maximum - header &&
            std::equal(data.begin(), data.begin() + header + size, backup.begin()) &&
            (header != 256 || little(data, 128, 4) <= 1), "Unsupported or inconsistent Android super metadata");
    check_super_checksum(Bytes(data.begin(), data.begin() + header), 12, data, true, sha256);
    const Bytes tables(data.begin() + header, data.begin() + header + size);
    check_super_checksum(tables, 48, data, false, sha256);

    struct Table { std::uint64_t offset, count, width; };
    std::array<Table, 4> desc{};
    constexpr std::array<unsigned, 4> widths{52, 24, 48, 64};
    std::set<std::pair<std::uint64_t, std::uint64_t>> spans;
    for (unsigned i = 0; i < desc.size(); ++i) {
        const auto field = 80 + 12 * i;
        auto &table = desc[i];
        table = {little(data, field, 4), little(data, field + 4, 4), little(data, field + 8, 4)};
        const auto length = table.count * table.width;
        require(table.width == widths[i] && table.count > 0 && table.count <= 4096 &&
                table.offset <= size && length <= size - table.offset &&
                spans.emplace(table.offset, table.offset + length).second, "Invalid Android super table bounds");
    }
    std::uint64_t last = 0;
    for (const auto &[first, end] : spans) {
        require(first == last, "Android super tables overlap or leave gaps");
        last = end;
    }
    require(last == size && desc[3].count == 1, "Expected one physical Android super device");
    const auto device = static_cast<unsigned>(desc[3].offset);
    const auto first_sector = little(tables, device, 8), sectors = capacity / 512;
    require(first_sector >= (metadata_end + 511) / 512 && first_sector < sectors &&
            little(tables, device + 16, 8) == capacity && super_name(tables, device + 24) == "super" &&
            little(tables, device + 60, 4) == 0, "Android super physical geometry differs");

    std::set<std::uint64_t> used_entries;
    spans.clear();
    for (unsigned i = 0; i < desc[0].count; ++i) {
        const auto p = static_cast<unsigned>(desc[0].offset + i * desc[0].width);
        const auto index = little(tables, p + 40, 4), count = little(tables, p + 44, 4);
        const auto attributes = little(tables, p + 36, 4);
        const auto name = super_name(tables, p);
        require((attributes & ~13ULL) == 0 && (count == 0 || !(attributes & 8ULL)) &&
                index <= desc[1].count && count <= desc[1].count - index &&
                little(tables, p + 48, 4) < desc[2].count && layout.partitions.count(name) == 0,
                "Unsupported Android super partition attributes or extent indices");
        layout.attributes.emplace(name, static_cast<unsigned>(attributes));
        auto &extents = layout.partitions[name];
        for (auto entry = index; entry < index + count; ++entry) {
            const auto e = static_cast<unsigned>(desc[1].offset + entry * desc[1].width);
            const auto length = little(tables, e, 8), type = little(tables, e + 8, 4);
            const auto start = little(tables, e + 12, 8);
            require(used_entries.insert(entry).second && length > 0 && length <= sectors &&
                    little(tables, e + 20, 4) == 0, "Invalid Android super extent");
            if (type == 0) {
                require(start >= first_sector && start < sectors && length <= sectors - start,
                        "Android super extent exceeds physical storage");
                require(spans.emplace(start, start + length).second, "Duplicate Android super extent");
            } else {
                require(type == 1 && start == 0, "Unsupported Android super extent type");
            }
            extents.push_back({start * 512, length * 512, type == 1});
        }
    }
    require(used_entries.size() == desc[1].count, "Unowned Android super extent");
    last = 0;
    for (const auto &[first, end] : spans) {
        require(first >= last, "Android super extents overlap");
        last = end;
    }
    return layout;
}

} // namespace uke::lp
