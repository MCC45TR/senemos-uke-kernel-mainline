// SPDX-License-Identifier: MIT
#pragma once

#include "state.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace uke::boot_selector::ab {

// Keep the update journal disjoint from the first two preference records.
constexpr off_t first_update = 2 * second_record;
constexpr off_t second_update = 3 * second_record;
using Digest = std::array<std::uint8_t, 32>;
enum class Slot : std::uint8_t { none, a, b };
enum class Phase : std::uint8_t { stable, staging, verified, trial };

inline bool release_token(std::string_view value) {
    return !value.empty() && value.size() < 128 && value.front() != '.' &&
        value.find("..") == std::string_view::npos &&
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-") == std::string_view::npos;
}

struct Cohort {
    Slot slot = Slot::none;
    std::string release;
    Digest boot{}, receipt{};

    bool valid() const {
        return (slot == Slot::a || slot == Slot::b) && release_token(release) &&
            boot != Digest{} && receipt != Digest{};
    }
    bool same(const Cohort &other) const {
        return slot == other.slot && release == other.release && boot == other.boot && receipt == other.receipt;
    }
};

struct Update {
    InstallId installation{};
    std::uint64_t generation = 0;
    Phase phase = Phase::stable;
    Cohort accepted, candidate;
    std::string failed_release;
    InstallId staging_boot{}, fedora_boot{}, android_boot{};

    bool healthy() const {
        return phase == Phase::trial && fedora_boot != InstallId{} && android_boot != InstallId{};
    }
};

inline bool valid(const Update &update) {
    if (update.installation == InstallId{} || !update.generation || !update.accepted.valid() ||
        (!update.failed_release.empty() && !release_token(update.failed_release))) return false;
    if (update.phase == Phase::stable)
        return update.candidate.same({}) && update.staging_boot == InstallId{} &&
            update.fedora_boot == InstallId{} && update.android_boot == InstallId{};
    if (update.phase != Phase::staging && update.phase != Phase::verified && update.phase != Phase::trial)
        return false;
    if (!update.candidate.valid() || update.candidate.slot == update.accepted.slot ||
        update.candidate.release == update.accepted.release || update.candidate.release == update.failed_release ||
        update.candidate.boot == update.accepted.boot || update.candidate.receipt == update.accepted.receipt ||
        update.staging_boot == InstallId{}) return false;
    if (update.phase != Phase::trial) return update.fedora_boot == InstallId{} && update.android_boot == InstallId{};
    return update.fedora_boot != update.staging_boot && update.android_boot != update.staging_boot &&
        (update.fedora_boot == InstallId{} || update.fedora_boot != update.android_boot);
}

inline void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

inline void begin(Update &update, const Cohort &running, const Cohort &candidate, const InstallId &boot) {
    require(valid(update) && update.phase == Phase::stable && update.accepted.same(running),
            "A stable verified running shared cohort is required");
    require(candidate.valid() && candidate.slot != running.slot && candidate.release != running.release &&
            candidate.release != update.failed_release && candidate.boot != running.boot &&
            candidate.receipt != running.receipt && boot != InstallId{},
            "Shared candidate must bind a different release and the inactive slot");
    update.candidate = candidate;
    update.staging_boot = boot;
    update.phase = Phase::staging;
}

inline void verified(Update &update, const Cohort &readback) {
    require(valid(update) && update.phase == Phase::staging && update.candidate.same(readback),
            "Verified inactive cohort must match the staged release record");
    update.phase = Phase::verified;
}

inline void arm(Update &update, const Cohort &running, const Cohort &readback) {
    require(valid(update) && update.phase == Phase::verified && update.accepted.same(running) &&
            update.candidate.same(readback), "Shared trial requires both verified boot cohorts");
    // Record the intent before changing the physical boot selection.
    update.phase = Phase::trial;
}

inline bool confirm(Update &update, const Cohort &running, Target system, const InstallId &boot) {
    require(valid(update) && update.phase == Phase::trial && update.candidate.same(running) &&
            os(system) && boot != InstallId{} && boot != update.staging_boot,
            "Health observation must identify the actual shared trial boot");
    auto &witness = system == Target::fedora ? update.fedora_boot : update.android_boot;
    const auto &other = system == Target::fedora ? update.android_boot : update.fedora_boot;
    require(boot != other, "One boot identity cannot confirm both systems");
    if (witness != InstallId{}) return false;
    witness = boot;
    return true;
}

inline void clear_candidate(Update &update) {
    update.phase = Phase::stable;
    update.candidate = {};
    update.staging_boot = {};
    update.fedora_boot = {};
    update.android_boot = {};
}

inline void accept(Update &update, const Cohort &successful_slot) {
    require(valid(update) && update.healthy() && update.candidate.same(successful_slot),
            "Both operating systems must confirm the shared slot before acceptance");
    update.accepted = update.candidate;
    clear_candidate(update);
}

inline void returned(Update &update, const Cohort &running, const InstallId &boot) {
    require(valid(update) && update.phase != Phase::stable && update.accepted.same(running) &&
            boot != InstallId{} && (update.phase != Phase::trial || boot != update.staging_boot),
            "Only a measured return to the accepted shared cohort can close the trial");
    if (update.phase == Phase::trial) update.failed_release = update.candidate.release;
    clear_candidate(update);
}

inline void write_cohort(Record &record, unsigned start, const Cohort &cohort) {
    record[start] = static_cast<std::uint8_t>(cohort.slot);
    std::copy(cohort.release.begin(), cohort.release.end(), record.begin() + start + 1);
    std::copy(cohort.boot.begin(), cohort.boot.end(), record.begin() + start + 129);
    std::copy(cohort.receipt.begin(), cohort.receipt.end(), record.begin() + start + 161);
}

inline std::string read_release(const Record &record, unsigned start) {
    const auto first = record.begin() + start;
    return {first, std::find(first, first + 128, 0)};
}

inline Cohort read_cohort(const Record &record, unsigned start) {
    Cohort result{};
    result.slot = static_cast<Slot>(record[start]);
    result.release = read_release(record, start + 1);
    std::copy_n(record.begin() + start + 129, result.boot.size(), result.boot.begin());
    std::copy_n(record.begin() + start + 161, result.receipt.size(), result.receipt.begin());
    return result;
}

inline Record encode(const Update &update) {
    require(valid(update), "Invalid shared update journal record");
    Record output{};
    constexpr std::array<std::uint8_t, 8> magic{'U', 'K', 'E', 'T', 'R', 'I', 'A', 1};
    std::copy(magic.begin(), magic.end(), output.begin());
    put(output, 8, 8, update.generation);
    std::copy(update.installation.begin(), update.installation.end(), output.begin() + 16);
    output[32] = static_cast<std::uint8_t>(update.phase);
    write_cohort(output, 64, update.accepted);
    write_cohort(output, 264, update.candidate);
    std::copy(update.failed_release.begin(), update.failed_release.end(), output.begin() + 464);
    std::copy(update.staging_boot.begin(), update.staging_boot.end(), output.begin() + 592);
    std::copy(update.fedora_boot.begin(), update.fedora_boot.end(), output.begin() + 608);
    std::copy(update.android_boot.begin(), update.android_boot.end(), output.begin() + 624);
    put(output, checksum_offset, 4, checksum(output));
    return output;
}

inline std::optional<Update> decode(const Record &bytes, const InstallId &installation) {
    Update update{};
    std::copy_n(bytes.begin() + 16, update.installation.size(), update.installation.begin());
    if (update.installation != installation) return std::nullopt;
    update.generation = get(bytes, 8, 8);
    update.phase = static_cast<Phase>(bytes[32]);
    update.accepted = read_cohort(bytes, 64);
    update.candidate = read_cohort(bytes, 264);
    update.failed_release = read_release(bytes, 464);
    std::copy_n(bytes.begin() + 592, update.staging_boot.size(), update.staging_boot.begin());
    std::copy_n(bytes.begin() + 608, update.fedora_boot.size(), update.fedora_boot.begin());
    std::copy_n(bytes.begin() + 624, update.android_boot.size(), update.android_boot.begin());
    if (!valid(update) || encode(update) != bytes) return std::nullopt;
    return update;
}

struct Current {
    Update update;
    off_t offset;
};

inline std::optional<Current> read(int fd, const InstallId &installation) {
    const auto first = read_record(fd, first_update);
    const auto second = read_record(fd, second_update);
    const auto a = decode(first, installation);
    const auto b = decode(second, installation);
    require(!a || !b || a->generation != b->generation || first == second, "Conflicting shared update generations");
    if (a && (!b || a->generation >= b->generation)) return Current{*a, first_update};
    if (b) return Current{*b, second_update};
    const auto current_epoch = [&installation](const Record &record) {
        return std::equal(installation.begin(), installation.end(), record.begin() + 16);
    };
    require(!current_epoch(first) && !current_epoch(second),
            "The current shared update journal is corrupt");
    return std::nullopt;
}

// Caller has the exclusive lock, a verified GPT identity, and storage size.
inline Update save(int fd, Update update) {
    const auto current = read(fd, update.installation);
    require((current ? current->update.generation : 0) == update.generation, "Shared update journal generation changed");
    require(update.generation < std::numeric_limits<std::uint64_t>::max(), "Shared update generation exhausted");
    ++update.generation;
    write_record(fd, current && current->offset == first_update ? second_update : first_update, encode(update));
    return update;
}

// A request is deliberately single-copy. A torn or lost request must never
// resurrect a previous choice. Preference and slot journals keep their v1 ABI.
constexpr off_t request_offset = second_record / 2;
static_assert(request_offset >= static_cast<off_t>(Record{}.size()) &&
              request_offset + Record{}.size() < second_record);

inline Record request_record(const State &settings, const Update &update, Target target) {
    auto bytes = uke::boot_selector::encode(settings);
    constexpr std::array<std::uint8_t, 8> magic{'U','K','E','N','E','X','T',1};
    std::copy(magic.begin(), magic.end(), bytes.begin());
    bytes[128] = static_cast<std::uint8_t>(target);
    put(bytes, 136, 8, update.generation);
    write_cohort(bytes, 144, update.accepted);
    put(bytes, checksum_offset, 4, checksum(bytes));
    return bytes;
}

// The caller holds the exclusive device lock for all journal operations.
inline void set_request(int fd, const State &settings, std::uint64_t expected,
                        Target target, std::string_view release) {
    require(settings.registration.valid(settings.installation) && settings.epoch != InstallId{} &&
            settings.generation == expected, "Invalid or stale boot request");
    if (target == Target::none) {
        write_record(fd, request_offset, {});
        return;
    }
    const auto current = read(fd, settings.epoch);
    require(os(target) && current && current->update.phase == Phase::stable &&
            current->update.accepted.release == release, "A stable running shared release is required");
    write_record(fd, request_offset, request_record(settings, current->update, target));
}

inline std::optional<Target> take_request(int fd, State settings, const Layout &layout,
                                          std::string_view release) {
    const auto bytes = read_record(fd, request_offset);
    if (bytes == Record{}) return std::nullopt;
    // Verify durable removal before returning a target, including on fallback.
    write_record(fd, request_offset, {});
    const auto target = static_cast<Target>(bytes[128]);
    if (!layout.android || !layout.fedora || !os(target) ||
        !settings.registration.valid(settings.installation) || settings.epoch == InstallId{} ||
        get(bytes, checksum_offset, 4) != checksum(bytes)) return std::nullopt;
    const auto current = read(fd, settings.epoch);
    if (!current || current->update.phase != Phase::stable ||
        current->update.accepted.release != release) return std::nullopt;
    // Only the coordinator's single probe increment may intervene.
    if (settings.probes && settings.generation > 1 && get(bytes, 8, 8) == settings.generation - 1) {
        --settings.probes;
        --settings.generation;
    }
    if (bytes != request_record(settings, current->update, target)) return std::nullopt;
    return target;
}

} // namespace uke::boot_selector::ab
