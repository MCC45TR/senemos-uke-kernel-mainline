// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace uke::boot_selector {

constexpr unsigned partition_bytes = 4 * 1024 * 1024;
constexpr unsigned second_record = 1024 * 1024;
constexpr unsigned probe_limit = 3;
constexpr unsigned max_timeout = 60;
using InstallId = std::array<std::uint8_t, 16>;
using Record = std::array<std::uint8_t, 4096>;

inline unsigned hex(char digit) {
    if (digit >= '0' && digit <= '9') return static_cast<unsigned>(digit - '0');
    if (digit >= 'a' && digit <= 'f') return static_cast<unsigned>(digit - 'a' + 10);
    throw std::invalid_argument("Expected lowercase hexadecimal");
}

inline InstallId parse_id(std::string_view text) {
    if (text.size() != 36) throw std::invalid_argument("Expected a lowercase GPT PARTUUID");
    InstallId id{};
    unsigned cursor = 0;
    for (unsigned byte = 0; byte < id.size(); ++byte) {
        if ((byte == 4 || byte == 6 || byte == 8 || byte == 10) && text[cursor++] != '-')
            throw std::invalid_argument("Invalid GPT PARTUUID separator");
        const auto high = hex(text[cursor++]);
        id[byte] = static_cast<std::uint8_t>((high << 4) | hex(text[cursor++]));
    }
    if (id == InstallId{}) throw std::invalid_argument("Empty GPT PARTUUID");
    return id;
}

struct Registration {
    InstallId fedora{}, userdata{}, super{}, rescue{};

    bool empty() const {
        return fedora == InstallId{} && userdata == InstallId{} && super == InstallId{} && rescue == InstallId{};
    }

    bool valid(const InstallId &state) const {
        if (fedora == InstallId{} || userdata == InstallId{} || super == InstallId{}) return false;
        const std::array<InstallId, 5> ids{state, fedora, userdata, super, rescue};
        for (unsigned i = 0; i < ids.size(); ++i) {
            for (unsigned j = i + 1; j < ids.size(); ++j)
                if (ids[i] == ids[j]) return false;
        }
        return true;
    }
};

enum class Target : std::uint8_t { none, fedora, android, rescue };
enum class Mode : std::uint8_t { menu, cover };

struct State {
    InstallId installation{};
    InstallId epoch{};
    Registration registration{};
    std::uint64_t generation = 0;
    Mode mode = Mode::menu;
    Target preferred = Target::fedora;
    Target last_success = Target::none;
    Target cover_closed = Target::android;
    unsigned timeout = 5;
    unsigned probes = 0;
    bool remember = false;
};

struct Layout {
    bool fedora;
    bool android;
    bool rescue;
};

struct Selection {
    Target target;
    bool menu;
    unsigned timeout;
};

inline bool os(Target target) {
    return target == Target::fedora || target == Target::android;
}

inline Selection select(const Layout &layout, const State &state, std::optional<bool> lid_closed) {
    if (!layout.fedora || !layout.android) {
        const auto target = layout.fedora ? Target::fedora : layout.android ? Target::android :
                            layout.rescue ? Target::rescue : Target::none;
        return {target, false, 0};
    }
    if (state.mode == Mode::cover) {
        if (!lid_closed.has_value()) return {state.preferred, false, 0};
        const bool android_when_closed = state.cover_closed == Target::android;
        return {*lid_closed == android_when_closed ? Target::android : Target::fedora, false, 0};
    }
    const auto initial = state.remember && os(state.last_success) ? state.last_success : state.preferred;
    return {initial, state.timeout > 0, state.timeout};
}

inline bool valid(const State &state) {
    return state.installation != InstallId{} && state.generation > 0 &&
           (state.registration.empty() || state.registration.valid(state.installation)) &&
           (state.mode == Mode::menu || state.mode == Mode::cover) &&
           os(state.preferred) && os(state.cover_closed) &&
           (state.last_success == Target::none || os(state.last_success)) &&
           state.timeout <= max_timeout && state.probes <= probe_limit;
}

inline std::uint64_t get(const Record &record, unsigned offset, unsigned bytes) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value |= static_cast<std::uint64_t>(record[offset + i]) << (8 * i);
    return value;
}

inline void put(Record &record, unsigned offset, unsigned bytes, std::uint64_t value) {
    for (unsigned i = 0; i < bytes; ++i)
        record[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

constexpr unsigned checksum_offset = 4092;

inline std::uint32_t checksum(const Record &record) {
    std::uint32_t crc = 0xffffffffU;
    for (unsigned i = 0; i < checksum_offset; ++i) {
        crc ^= record[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

inline Record encode(const State &state) {
    if (!valid(state)) throw std::invalid_argument("Invalid boot selector state");
    Record record{};
    constexpr std::array<std::uint8_t, 8> magic{'U', 'K', 'E', 'B', 'O', 'O', 'T', 1};
    for (unsigned i = 0; i < magic.size(); ++i) record[i] = magic[i];
    put(record, 8, 8, state.generation);
    for (unsigned i = 0; i < state.installation.size(); ++i) {
        record[16 + i] = state.installation[i];
        record[48 + i] = state.registration.fedora[i];
        record[64 + i] = state.registration.userdata[i];
        record[80 + i] = state.registration.super[i];
        record[96 + i] = state.registration.rescue[i];
        record[112 + i] = state.epoch[i];
    }
    record[32] = static_cast<std::uint8_t>(state.mode);
    record[33] = static_cast<std::uint8_t>(state.preferred);
    record[34] = static_cast<std::uint8_t>(state.last_success);
    record[35] = static_cast<std::uint8_t>(state.cover_closed);
    record[36] = static_cast<std::uint8_t>(state.timeout);
    record[37] = static_cast<std::uint8_t>(state.probes);
    record[38] = state.remember ? 1 : 0;
    put(record, checksum_offset, 4, checksum(record));
    return record;
}

inline std::optional<State> decode(const Record &record, const InstallId &installation) {
    State state{};
    for (unsigned i = 0; i < state.installation.size(); ++i) {
        state.installation[i] = record[16 + i];
        state.registration.fedora[i] = record[48 + i];
        state.registration.userdata[i] = record[64 + i];
        state.registration.super[i] = record[80 + i];
        state.registration.rescue[i] = record[96 + i];
        state.epoch[i] = record[112 + i];
    }
    if (state.installation != installation) return std::nullopt;
    state.generation = get(record, 8, 8);
    state.mode = static_cast<Mode>(record[32]);
    state.preferred = static_cast<Target>(record[33]);
    state.last_success = static_cast<Target>(record[34]);
    state.cover_closed = static_cast<Target>(record[35]);
    state.timeout = record[36];
    state.probes = record[37];
    state.remember = record[38] != 0;
    // Re-encoding verifies the format version, checksum and reserved bytes.
    if (!valid(state) || encode(state) != record) return std::nullopt;
    return state;
}

#ifndef _WIN32
inline Record read_record(int fd, off_t offset) {
    Record record{};
    std::size_t done = 0;
    while (done < record.size()) {
        const auto count = pread(fd, record.data() + done, record.size() - done, offset + static_cast<off_t>(done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("Cannot read a complete boot selector record");
        done += static_cast<std::size_t>(count);
    }
    return record;
}

struct Current {
    State state;
    off_t offset;
};

inline std::optional<Current> read_state(int fd, const InstallId &installation) {
    const auto first = read_record(fd, 0);
    const auto second = read_record(fd, second_record);
    const auto a = decode(first, installation);
    const auto b = decode(second, installation);
    if (a && b && a->generation == b->generation && first != second)
        throw std::runtime_error("Ambiguous boot selector generation");
    if (a && (!b || a->generation >= b->generation)) return Current{*a, 0};
    if (b) return Current{*b, second_record};
    return std::nullopt;
}

inline void write_record(int fd, off_t destination, const Record &record) {
    std::size_t done = 0;
    while (done < record.size()) {
        const auto count = pwrite(fd, record.data() + done, record.size() - done,
                                  destination + static_cast<off_t>(done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("Cannot write boot selector record");
        done += static_cast<std::size_t>(count);
    }
    int status;
    do { status = fdatasync(fd); } while (status < 0 && errno == EINTR);
    if (status < 0 || read_record(fd, destination) != record)
        throw std::runtime_error("Cannot verify durable boot selector record");
}

// The caller holds the exclusive storage lock and has verified the extent.
inline State save(int fd, State state) {
    const auto current = read_state(fd, state.installation);
    if ((current ? current->state.generation : 0) != state.generation)
        throw std::runtime_error("Boot selector state changed during update");
    if (state.generation == std::numeric_limits<std::uint64_t>::max())
        throw std::runtime_error("Boot selector generation exhausted");
    ++state.generation;
    write_record(fd, current && current->offset == 0 ? second_record : 0, encode(state));
    return state;
}
#endif

} // namespace uke::boot_selector
