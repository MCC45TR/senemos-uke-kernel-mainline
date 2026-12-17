// SPDX-License-Identifier: MIT
#include "../../boot/image/boot-selector/input.hpp"
#include "../../boot/image/boot-selector/publication.hpp"
#include "../../boot/image/boot-selector/fedora-health.hpp"
#include "../../boot/image/boot-selector/state.hpp"

#include <cassert>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace uke::boot_selector;

void touch_test() {
    const MenuGeometry panel{3200, 2136};
    const int x = 1600;
    const int y = 1068;
    const int other = y - 14 * static_cast<int>(panel.scale());
    assert(panel.hit(x, y) == Target::android);
    assert(panel.hit(x, other) == Target::fedora);
    assert(panel.hit(0, 0) == Target::none);
    assert(panel.hit(x, y - 30) == Target::none);
    assert(panel.matches(3200, 2136) && !panel.matches(2136, 3200));
    TouchGesture touch{panel, 3200, 2136, 0};
    const auto frame = [&] { return touch.event(EV_SYN, SYN_REPORT, 0); };
    const auto down = [&](int row) {
        touch.event(EV_ABS, ABS_MT_TRACKING_ID, 5);
        touch.event(EV_ABS, ABS_MT_POSITION_X, x);
        touch.event(EV_ABS, ABS_MT_POSITION_Y, row);
        assert(frame() == Target::none);
    };
    const auto up = [&] {
        touch.event(EV_ABS, ABS_MT_TRACKING_ID, -1);
        return frame();
    };
    down(y);
    assert(up() == Target::android);
    down(other);
    assert(up() == Target::fedora);
    down(other);
    touch.event(EV_ABS, ABS_MT_POSITION_Y, y);
    assert(frame() == Target::none && up() == Target::none);
    // Retapping the endpoint of a cancelled swipe can yield no axis events.
    touch.event(EV_ABS, ABS_MT_TRACKING_ID, 6);
    assert(frame() == Target::none && up() == Target::android);
    touch.event(EV_ABS, ABS_MT_TRACKING_ID, 7);
    touch.event(EV_ABS, ABS_MT_POSITION_Y, other);
    assert(frame() == Target::none && up() == Target::fedora);
    // An unknown slot must not inherit either coordinate from slot zero.
    touch.event(EV_ABS, ABS_MT_SLOT, 1);
    touch.event(EV_ABS, ABS_MT_TRACKING_ID, 8);
    touch.event(EV_ABS, ABS_MT_POSITION_Y, y);
    assert(frame() == Target::none && up() == Target::none);
    touch.event(EV_ABS, ABS_MT_TRACKING_ID, 9);
    touch.event(EV_ABS, ABS_MT_POSITION_X, x);
    assert(frame() == Target::none && up() == Target::android);
    touch.event(EV_ABS, ABS_MT_SLOT, 0);
    touch.event(EV_ABS, ABS_MT_TRACKING_ID, 10);
    assert(frame() == Target::none && up() == Target::fedora);
    down(other);
    touch.event(EV_ABS, ABS_MT_POSITION_Y, y);
    assert(up() == Target::none);
    down(y);
    touch.event(EV_ABS, ABS_MT_SLOT, 1);
    down(other);
    assert(up() == Target::none);
    touch.event(EV_ABS, ABS_MT_SLOT, 0);
    assert(up() == Target::none);
    down(y);
    touch.event(EV_SYN, SYN_DROPPED, 0);
    assert(up() == Target::none);
    assert(menu_keys("pmic_resin") && menu_keys("gpio-keys") && !menu_keys("USB Keyboard"));
}

void observation_test(const std::string &directory) {
    const auto helper = directory + "/check-profile";
    const auto file = helper.c_str();
    const std::string unified = "rdinit=/init senemos.boot=unified-v1 androidboot.slot_suffix=_b";
    assert(fedora_observation_matches("root=PARTLABEL=linux rw", "linux", file));
    assert(fedora_observation_matches("root=PARTLABEL=userdata", "userdata", file));
    assert(!fedora_observation_matches("root=PARTLABEL=userdata", "linux", file));
    assert(!fedora_observation_matches("root=PARTLABEL=linux root=PARTLABEL=linux", "linux", file));
    assert(!fedora_observation_matches(unified, "linux", file));
    const auto response = [&](const char *output) {
        std::ofstream(helper) << "#!/bin/sh\n[ \"$#:$1\" = 1:check ] || exit 1\n" << output << '\n';
        assert(chmod(file, 0700) == 0);
    };
    response("echo linux");
    assert(fedora_observation_matches(unified, "linux", file));
    assert(!fedora_observation_matches(unified, "userdata", file));
    assert(!fedora_observation_matches(unified + " root=PARTLABEL=linux", "linux", file));
    assert(!fedora_observation_matches(unified + " senemos.boot=shared-v1", "linux", file));
    for (const auto result : {"echo userdata", "echo linux; exit 1", "echo linux; echo linux", "printf linux",
                              "exec yes linux"}) {
        response(result);
        assert(!fedora_observation_matches(unified, "linux", file));
    }
}

int main(int argc, char **argv) {
    assert(argc == 2);
    observation_test(argv[1]);
    touch_test();
    State state;
    state.installation[0] = 5;
    state.registration.fedora[0] = 11;
    state.registration.userdata[0] = 12;
    state.registration.super[0] = 13;
    assert(state.registration.valid(state.installation));
    auto duplicate = state.registration;
    duplicate.super = duplicate.fedora;
    assert(!duplicate.valid(state.installation));
    const Layout both{true, true, true};
    assert(select({true, false, false}, state, std::nullopt).target == Target::fedora);
    assert(!select({true, false, false}, state, std::nullopt).menu);
    assert(select({false, true, true}, state, std::nullopt).target == Target::android);
    assert(select({false, false, true}, state, std::nullopt).target == Target::rescue);
    assert(select({}, state, std::nullopt).target == Target::none);
    auto menu = select(both, state, std::nullopt);
    assert(menu.target == Target::fedora && menu.menu && menu.timeout == 5);
    state.mode = Mode::cover;
    assert(select(both, state, false).target == Target::fedora);
    assert(select(both, state, true).target == Target::android);
    state.cover_closed = Target::fedora;
    assert(select(both, state, false).target == Target::android);
    assert(select(both, state, true).target == Target::fedora);
    assert(select(both, state, std::nullopt).target == Target::fedora);
    assert(!select(both, state, true).menu);
    state.mode = Mode::menu;
    state.remember = true;
    state.last_success = Target::android;
    assert(select(both, state, std::nullopt).target == Target::android);
    state.timeout = 0;
    assert(!select(both, state, std::nullopt).menu);
    assert(short_press(400000, 410000) && !short_press(400000, 1400000) && !short_press(400000, 399999));

    std::string path = std::string(argv[1]) + "/state.XXXXXX";
    const auto fd = mkstemp(path.data());
    assert(fd >= 0 && unlink(path.c_str()) == 0 && ftruncate(fd, partition_bytes) == 0);
    const auto first = save(fd, state);
    assert(first.generation == 1 && read_state(fd, first.installation)->offset == 0);
    constexpr auto partuuid = "6d30d115-e151-47ab-9fde-1d043eda6566";
    constexpr auto boot = "f1d24775-385b-40a1-a8a5-0ec3f5036cfa";
    constexpr auto boot_two = "059b62bf-a288-4b27-8681-b6a483e4d550";
    constexpr auto boot_three = "de60bfda-fed0-40d2-a002-475447cdf101";
    constexpr auto boot_four = "861d3aa8-f73e-40f0-9ca4-80c98685b46e";
    auto observation = observe_fedora({}, partuuid, boot);
    assert(observation && observation->back() == '\n' && (*observation)[observation->size() - 2] == '1');
    assert(!observe_fedora(*observation, partuuid, boot));
    observation = observe_fedora(*observation, partuuid, boot_two);
    assert(observation && (*observation)[observation->size() - 2] == '2');
    observation = observe_fedora(*observation, partuuid, boot_three);
    assert(observation && (*observation)[observation->size() - 2] == '3');
    assert(!observe_fedora(*observation, partuuid, boot_four));
    observation = observe_fedora(*observation, boot, boot_four);
    assert(observation && (*observation)[observation->size() - 2] == '1');
    const auto published = status_text(partuuid, boot, first);
    assert(active_partition(published, boot) == partuuid);
    assert(published.find("\nmenu\nfedora\n0\n1\nfedora\n1\n") != std::string::npos);
    bool old_publication = false;
    try { active_partition(published, "059b62bf-a288-4b27-8681-b6a483e4d550"); }
    catch (const std::runtime_error &) { old_publication = true; }
    assert(old_publication);
    state = first;
    state.timeout = 17;
    const auto second = save(fd, state);
    auto readback = read_state(fd, state.installation);
    assert(second.generation == 2 && readback->offset == second_record && readback->state.timeout == 17);
    assert(!read_state(fd, InstallId{}));
    bool stale = false;
    try { save(fd, first); } catch (const std::runtime_error &) { stale = true; }
    assert(stale);

    auto interrupted = second;
    ++interrupted.generation;
    interrupted.timeout = 23;
    const auto record = encode(interrupted);
    // The new record's checksum never reaches storage.
    assert(pwrite(fd, record.data(), 128, 0) == 128);
    readback = read_state(fd, state.installation);
    assert(readback->offset == second_record && readback->state.generation == 2 && readback->state.timeout == 17);
    auto conflicting = second;
    conflicting.timeout = 19;
    const auto different_record = encode(conflicting);
    assert(pwrite(fd, different_record.data(), different_record.size(), 0) == static_cast<ssize_t>(different_record.size()));
    bool ambiguous = false;
    try { read_state(fd, state.installation); } catch (const std::runtime_error &) { ambiguous = true; }
    assert(ambiguous);
    close(fd);
}
