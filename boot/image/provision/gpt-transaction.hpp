// SPDX-License-Identifier: MIT
#pragma once

#include "gpt-metadata.hpp"
#include "../boot-selector/state.hpp"

#include <set>

namespace uke::provision {

constexpr std::uint64_t mib = 1024 * 1024;
constexpr std::uint64_t gib = 1024 * mib;
constexpr std::size_t entry_bytes = 128;
using Entry = std::array<unsigned char, entry_bytes>;
using Guid = std::array<unsigned char, 16>;
enum class GptAction { setup, restore };

inline Entry entry_at(const Snapshot &snapshot, unsigned index) {
    Entry entry{};
    std::copy_n(snapshot[2].bytes.begin() + index * entry_bytes, entry.size(), entry.begin());
    return entry;
}

inline std::uint64_t entry_value(const Entry &entry, unsigned at) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= static_cast<std::uint64_t>(entry.at(at + i)) << (8 * i);
    return value;
}

inline bool has_name(const Entry &entry, std::string_view name) {
    for (unsigned i = 0; i < 36; ++i) {
        const auto expected = i < name.size() ? static_cast<unsigned char>(name[i]) : 0U;
        if (entry[56 + i * 2] != expected || entry[57 + i * 2] != 0) return false;
    }
    return true;
}

inline Guid gpt_type(std::string_view name) {
    auto bytes = boot_selector::parse_id(name);
    std::reverse(bytes.begin(), bytes.begin() + 4);
    std::reverse(bytes.begin() + 4, bytes.begin() + 6);
    std::reverse(bytes.begin() + 6, bytes.begin() + 8);
    return bytes;
}

struct NamedRole {
    std::string_view name;
    std::uint64_t minimum, maximum;
};

constexpr std::array<NamedRole, 7> roles{{
    {"userdata", 64 * gib, max_disk},
    {"uke_boot_state", 4 * mib, 4 * mib},
    {"fedora_rescue", mib, max_disk},
    {"esp", 512000000, 4 * gib},
    {"linux_boot", 512000000, max_disk},
    {"linux", 40 * gib, max_disk},
    {"linux_swap", gib, max_disk},
}};

inline void check_entries(const Snapshot &snapshot, const Header &header, Geometry disk) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> extents;
    std::set<Guid> identities;
    for (unsigned i = 0; i < header.entries; ++i) {
        const auto entry = entry_at(snapshot, i);
        if (entry == Entry{}) continue;
        Guid type{}, id{};
        std::copy_n(entry.begin(), type.size(), type.begin());
        std::copy_n(entry.begin() + 16, id.size(), id.begin());
        const auto first = entry_value(entry, 32), last = entry_value(entry, 40);
        const bool oem_reservation = disk.sector == 4096 && has_name(entry, "last_parti") &&
            entry_value(entry, 48) == (1ULL << 60) && last == header.last;
        require((type != Guid{} || oem_reservation) && id != Guid{} && identities.insert(id).second &&
                first >= header.first && first <= last && last <= header.last,
                "GPT contains an invalid partition entry");
        extents.emplace_back(first, last);
    }
    std::sort(extents.begin(), extents.end());
    for (std::size_t i = 1; i < extents.size(); ++i)
        require(extents[i - 1].second < extents[i].first, "GPT partition entries overlap");
}

inline void check_header_preservation(const Bytes &stock, const Bytes &split) {
    for (std::size_t i = 0; i < stock.size(); ++i) {
        const bool changed_field = (i >= 16 && i < 20) || (i >= 80 && i < 84) || (i >= 88 && i < 92);
        require(changed_field || stock[i] == split[i], "A protected GPT header field changed");
    }
}

inline void check_split(const Snapshot &stock, const Snapshot &split, Geometry disk) {
    const auto old_header = check_snapshot(stock, disk);
    const auto new_header = check_snapshot(split, disk);
    require(old_header.entries <= new_header.entries && stock[0].bytes == split[0].bytes,
            "The GPT entry reserve or protective MBR changed");
    check_header_preservation(stock[1].bytes, split[1].bytes);
    check_header_preservation(stock[4].bytes, split[4].bytes);
    check_entries(stock, old_header, disk);
    check_entries(split, new_header, disk);

    unsigned userdata_index = old_header.entries;
    unsigned super_count = 0;
    for (unsigned i = 0; i < old_header.entries; ++i) {
        const auto old = entry_at(stock, i);
        if (has_name(old, "userdata")) {
            require(userdata_index == old_header.entries, "Original GPT has duplicate userdata entries");
            userdata_index = i;
        }
        if (has_name(old, "super")) ++super_count;
    }
    require(userdata_index < old_header.entries && super_count == 1,
            "Original GPT lacks a unique Android userdata or super entry");
    auto old_userdata = entry_at(stock, userdata_index);
    const auto new_userdata = entry_at(split, userdata_index);
    const auto first = entry_value(old_userdata, 32), end = entry_value(old_userdata, 40) + 1;
    const auto alignment = mib / disk.sector;
    require(first % alignment == 0 && entry_value(old_userdata, 48) == 0,
            "Original userdata is not aligned or carries protected attributes");
    std::copy_n(new_userdata.begin() + 40, 8, old_userdata.begin() + 40);
    require(new_userdata == old_userdata && entry_value(new_userdata, 40) + 1 < end,
            "Android userdata identity or original start changed");
    constexpr std::array<std::uint64_t, 3> stock_userdata_sizes{0x73d7700000, 0x37d7700000, 0x1a767fb000};
    const auto remaining = (entry_value(new_userdata, 40) + 1 - first) * disk.sector;
    require(std::find(stock_userdata_sizes.begin(), stock_userdata_sizes.end(), remaining) ==
            stock_userdata_sizes.end(), "Android userdata would match a Fedora-only Fastboot size");

    const auto linux_type = gpt_type("0fc63daf-8483-4772-8e79-3d69d8477de4");
    const auto esp_type = gpt_type("c12a7328-f81f-11d2-ba4b-00a0c93ec93b");
    const auto swap_type = gpt_type("0657fd6d-a4ab-43c4-84e5-0933c84b4f4f");
    std::array<Entry, roles.size()> selected{};
    selected[0] = new_userdata;
    for (unsigned i = 0; i < table_bytes / entry_bytes; ++i) {
        if (i == userdata_index) continue;
        const auto old = entry_at(stock, i);
        const auto current = entry_at(split, i);
        if (i >= new_header.entries || old != Entry{}) {
            require(old == current && (i < old_header.entries || i >= new_header.entries),
                    "A protected GPT partition or reserved slot changed");
            continue;
        }
        if (current == Entry{}) continue;
        const auto role = std::find_if(roles.begin() + 1, roles.end(), [&](const auto &field) {
            return has_name(current, field.name);
        });
        require(role != roles.end(), "Unsupported new GPT partition name");
        const auto index = static_cast<std::size_t>(role - roles.begin());
        const auto &type = role->name == "esp" ? esp_type : role->name == "linux_swap" ? swap_type : linux_type;
        require(selected[index] == Entry{} && std::equal(type.begin(), type.end(), current.begin()) &&
                entry_value(current, 48) == 0, "A new GPT partition has an invalid type, attributes or duplicate role");
        selected[index] = current;
    }

    require(selected[1] != Entry{} && selected[5] != Entry{}, "The new layout needs boot state and Fedora root");
    std::uint64_t cursor = first;
    for (std::size_t i = 0; i < roles.size(); ++i) {
        const auto &entry = selected[i];
        if (entry == Entry{}) continue;
        const auto stop = entry_value(entry, 40) + 1;
        require(entry_value(entry, 32) == cursor && stop > cursor && stop <= end && stop % alignment == 0,
                "New partition escapes the original userdata allocation or violates its order");
        const auto size = (stop - cursor) * disk.sector;
        require(size >= roles[i].minimum && size <= roles[i].maximum, "New GPT partition has an invalid size");
        cursor = stop;
    }
    require(end - cursor < alignment, "New layout leaves unaccounted space inside the aligned userdata allocation");

    // The OEM reservation beyond the declared array must stay byte exact on both copies.
    const auto end_of_entries = static_cast<std::ptrdiff_t>(new_header.entries * entry_bytes);
    for (const unsigned side : {2U, 3U}) {
        const auto &old = stock[side].bytes;
        const auto &current = split[side].bytes;
        require(std::equal(old.begin() + end_of_entries, old.end(), current.begin() + end_of_entries),
                "Reserved GPT table padding changed");
    }
}

inline bool same_snapshot(const Snapshot &a, const Snapshot &b) {
    return std::equal(a.begin(), a.end(), b.begin(), [](const Region &x, const Region &y) {
        return x.offset == y.offset && x.bytes == y.bytes;
    });
}

inline void check_transition(const Snapshot &stock, const Snapshot &before,
                             const Snapshot &target, Geometry disk, GptAction action) {
    const bool setup = action == GptAction::setup;
    require(same_snapshot(stock, setup ? before : target), "Transition does not use the exact original GPT");
    check_split(stock, setup ? target : before, disk);
}

constexpr std::array<unsigned, 4> gpt_write_order{3U, 4U, 2U, 1U};

inline std::size_t verify_preimage(int fd, const Snapshot &before, const Snapshot &target,
                                   Geometry disk, bool resume) {
    const auto live = read_snapshot(fd, disk);
    std::size_t next = 0;
    if (resume) {
        auto checkpoint = before;
        bool recognized = same_snapshot(live, checkpoint);
        for (std::size_t i = 0; i < gpt_write_order.size(); ++i) {
            checkpoint[gpt_write_order[i]] = target[gpt_write_order[i]];
            if (same_snapshot(live, checkpoint)) {
                recognized = true;
                next = i + 1;
            }
        }
        require(recognized, "Live GPT differs from every verified checkpoint in this transaction");
    } else {
        require(same_snapshot(live, before), "Current GPT differs from the reviewed preimage");
    }
    require(matches_snapshot(fd, live), "Current GPT changed during verification");
    return next;
}

inline void commit_gpt(int fd, const Snapshot &stock, const Snapshot &before, const Snapshot &target,
                       Geometry disk, GptAction action, bool resume, unsigned stop_after = 0) {
    check_transition(stock, before, target, disk, action);
    auto next = verify_preimage(fd, before, target, disk, resume);
    unsigned writes = 0;
    // Verify each durable range while the other GPT copy remains available.
    for (; next < gpt_write_order.size(); ++next) {
        const auto index = gpt_write_order[next];
        const auto &region = target[index];
        if (region.bytes == before[index].bytes) continue;
        std::size_t done = 0;
        while (done < region.bytes.size()) {
            const auto count = pwrite(fd, region.bytes.data() + done, region.bytes.size() - done,
                                      static_cast<off_t>(region.offset + done));
            if (count < 0 && errno == EINTR) continue;
            require(count > 0, "GPT write incomplete. Recapture the disk before retrying.");
            done += static_cast<std::size_t>(count);
        }
        int sync_status;
        do { sync_status = fdatasync(fd); } while (sync_status < 0 && errno == EINTR);
        require(sync_status == 0 && read_at(fd, region.offset, region.bytes.size()) == region.bytes,
                "GPT durability or readback failed. Recapture the disk before retrying.");
        require(++writes != stop_after, "Interrupted after a verified GPT write");
    }
    require(matches_snapshot(fd, target), "Final GPT readback differs. Recapture the disk before retrying.");
}

} // namespace uke::provision
