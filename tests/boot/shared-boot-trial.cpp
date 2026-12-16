// SPDX-License-Identifier: MIT
#include "../../boot/image/boot-selector/trial.hpp"

#include <cassert>
#include <cstdlib>

using uke::boot_selector::InstallId;
using uke::boot_selector::Target;
using namespace uke::boot_selector::ab;

template<class Test>
void refuses(Test test) {
    bool rejected = false;
    try { test(); } catch (const std::runtime_error &) { rejected = true; }
    assert(rejected);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    std::string path = std::string(argv[1]) + "/trial.XXXXXX";
    const auto fd = mkstemp(path.data());
    assert(fd >= 0 && unlink(path.c_str()) == 0 &&
           ftruncate(fd, uke::boot_selector::partition_bytes) == 0);
    const Cohort accepted{Slot::a, "7.3.8-31-unstable", {31}, {32}};
    const Cohort candidate{Slot::b, "7.3.8-32-unstable", {33}, {34}};
    auto wrong = candidate;
    wrong.receipt[1] = 1;
    auto same_slot = candidate;
    same_slot.slot = Slot::a;
    const InstallId installation{1}, staging{2}, fedora{3}, android{4}, fallback{5};
    Update state{};
    state.installation = installation;
    state.accepted = accepted;
    state = save(fd, state);
    assert(state.generation == 1);
    namespace selector = uke::boot_selector;
    selector::State settings{};
    settings.installation = {9};
    settings.epoch = installation;
    settings.registration = {{10}, {11}, {12}, {}};
    settings = selector::save(fd, settings);
    const selector::Layout both{true, true, false};
    auto consume = [&](const selector::State &s, const selector::Layout &layout = {true, true, false}) {
        return take_request(fd, s, layout, accepted.release);
    };
    auto request = [&] {
        set_request(fd, settings, settings.generation, Target::android, accepted.release);
    };
    assert(!consume(settings));
    refuses([&] { set_request(fd, settings, 100, Target::android, accepted.release); });
    refuses([&] { set_request(fd, settings, 1, Target::rescue, accepted.release); });
    refuses([&] { set_request(fd, settings, 1, Target::android, candidate.release); });
    request();
    assert(consume(settings) == Target::android && !consume(settings));
    request();
    set_request(fd, settings, settings.generation, Target::none, accepted.release);
    assert(!consume(settings));
    request();
    assert(!consume(settings, {true, false, true}) && !consume(settings, both));
    request();
    assert(!take_request(fd, settings, both, candidate.release));
    request();
    auto corrupt = selector::read_record(fd, request_offset);
    corrupt[23] ^= 1;
    selector::write_record(fd, request_offset, corrupt);
    assert(!consume(settings));
    request();
    auto changed = settings;
    changed.epoch = InstallId{25};
    assert(!consume(changed));
    request();
    // A verified layout probe normally happens just before routing.
    ++settings.probes;
    settings = selector::save(fd, settings);
    assert(consume(settings) == Target::android);
    request();
    ++settings.timeout;
    settings = selector::save(fd, settings);
    assert(!consume(settings));
    set_request(fd, settings, settings.generation, Target::fedora, accepted.release);
    assert(consume(settings) == Target::fedora);
    assert(selector::encode(selector::read_state(fd, settings.installation)->state) == selector::encode(settings));
    assert(read(fd, installation)->update.generation == 1);
    request();
    refuses([&] { begin(state, accepted, same_slot, staging); });
    begin(state, accepted, candidate, staging);
    state = save(fd, state);
    assert(!consume(settings));
    refuses(request);
    refuses([&] { verified(state, wrong); });
    refuses([&] { arm(state, accepted, candidate); });
    verified(state, candidate);
    state = save(fd, state);
    refuses([&] { confirm(state, candidate, Target::fedora, fedora); });
    arm(state, accepted, candidate);
    state = save(fd, state);
    const auto interrupted = state;
    refuses([&] { confirm(state, candidate, Target::fedora, staging); });
    refuses([&] { confirm(state, wrong, Target::fedora, fedora); });
    assert(confirm(state, candidate, Target::fedora, fedora));
    state = save(fd, state);
    assert(!confirm(state, candidate, Target::fedora, fedora));
    refuses([&] { accept(state, candidate); });
    refuses([&] { confirm(state, candidate, Target::android, fedora); });
    assert(confirm(state, candidate, Target::android, android) && state.healthy());

    // Simulate a loss of power during the second OS's acknowledgement.
    auto torn = state;
    ++torn.generation;
    const auto bytes = encode(torn);
    const auto last = read(fd, installation);
    assert(last && last->update.fedora_boot == fedora);
    const auto destination = last->offset == first_update ? second_update : first_update;
    assert(pwrite(fd, bytes.data(), 700, destination) == 700);
    const auto recovered = read(fd, installation);
    assert(recovered && recovered->update.generation == last->update.generation);
    assert(!recovered->update.healthy() && recovered->update.accepted.same(accepted));
    assert(!read(fd, InstallId{13}));
    refuses([&] { save(fd, interrupted); });
    state = save(fd, state);
    assert(read(fd, installation)->update.healthy());
    accept(state, candidate);
    state = save(fd, state);
    assert(state.phase == Phase::stable && state.accepted.same(candidate));

    const Cohort later{Slot::a, "7.3.8-33-unstable", {35}, {36}};
    begin(state, candidate, later, android);
    returned(state, candidate, android);
    assert(state.failed_release.empty());
    begin(state, candidate, later, android);
    verified(state, later);
    arm(state, candidate, later);
    refuses([&] { returned(state, candidate, android); });
    returned(state, candidate, fallback);
    assert(state.phase == Phase::stable && state.accepted.same(candidate) && state.failed_release == later.release);
    refuses([&] { begin(state, candidate, later, fallback); });

    // Two damaged records from this epoch must not permit a fresh seed.
    const std::uint8_t damaged = 0xff;
    assert(pwrite(fd, &damaged, sizeof(damaged), first_update) == sizeof(damaged));
    assert(pwrite(fd, &damaged, sizeof(damaged), second_update) == sizeof(damaged));
    refuses([&] { read(fd, installation); });
    assert(!read(fd, InstallId{13}));
    close(fd);
}
