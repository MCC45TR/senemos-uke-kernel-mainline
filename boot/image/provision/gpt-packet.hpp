// SPDX-License-Identifier: MIT
#pragma once

#include "gpt-transaction.hpp"

#include <charconv>

namespace uke::provision {

constexpr std::size_t max_packet_size = 3 * (32768 + 3 * 4096) + 192;

inline std::uint64_t number(std::string_view value) {
    std::uint64_t parsed{};
    const auto result = std::from_chars(value.begin(), value.end(), parsed);
    require(result.ec == std::errc{} && result.ptr == value.end(), "Invalid transaction number");
    return parsed;
}

inline std::string_view token(std::string_view &header, char delimiter) {
    const auto next = header.find(delimiter);
    require(next != std::string_view::npos, "Missing transaction header field");
    const auto value = header.substr(0, next);
    header.remove_prefix(next + 1);
    return value;
}

inline bool valid_digest(std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

inline Snapshot packet_snapshot(std::string_view &contents, Geometry disk) {
    auto result = empty_snapshot(disk);
    for (auto &region : result) {
        require(contents.size() >= region.bytes.size(), "Missing GPT bytes");
        std::copy_n(contents.begin(), region.bytes.size(), region.bytes.begin());
        contents.remove_prefix(region.bytes.size());
    }
    return result;
}

struct Packet {
    Geometry disk;
    GptAction action;
    std::string unit;
    Snapshot stock, before, target;
};

inline Packet parse_packet(const Bytes &packet, std::string_view sha, std::string_view phrase) {
    require(!packet.empty() && packet.size() <= max_packet_size && valid_digest(sha) &&
            digest(packet) == sha, "GPT transaction digest does not match approval");
    std::string_view contents(reinterpret_cast<const char *>(packet.data()), packet.size());
    require(token(contents, '\n') == "UKE-GPT-APPLY 1", "Unsupported GPT transaction version");
    const auto sector = number(token(contents, ' '));
    const auto capacity = number(token(contents, ' '));
    const auto action_name = token(contents, ' ');
    const auto unit = token(contents, '\n');
    require(unit == "-" || valid_digest(unit), "Invalid GPT unit identity");
    require(sector == 512 || sector == 4096, "Unsupported transaction sector size");
    const auto disk = geometry(capacity, static_cast<unsigned>(sector));
    require(action_name == "setup" || action_name == "restore-default", "Unexpected GPT transaction action");
    const auto action = action_name == "setup" ? GptAction::setup : GptAction::restore;
    require(phrase == (action == GptAction::setup ? "ERASE USERDATA" : "RESTORE DEFAULT"),
            "The exact destructive confirmation is required");
    require(contents.size() == 3 * disk.snapshot_size(), "Unexpected number of GPT metadata bytes");
    return {disk, action, std::string(unit), packet_snapshot(contents, disk),
            packet_snapshot(contents, disk), packet_snapshot(contents, disk)};
}

} // namespace uke::provision
