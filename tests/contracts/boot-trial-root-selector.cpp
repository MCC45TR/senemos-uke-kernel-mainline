// SPDX-License-Identifier: GPL-2.0-only
#include <array>
#include <cassert>
#include <cstring>
#include <string>

#define UKE_INIT
#include "../../kernel/overlay/arch/arm64/kernel/uke-root-selector.h"

int main()
{
    constexpr auto base = "root=PARTLABEL=linux rootfstype=ext4,f2fs,xfs,btrfs panic=0";
    constexpr auto id = "25fe6520-5c76-4ee4-8695-aed198b8fa99";
    const std::string trial = std::string("senemos.boot_trial=") + id;
    std::array<char, 256> cmdline{};
    auto check = [&](const std::string &handoff, int result, std::size_t capacity = 256) {
        std::strcpy(cmdline.data(), base);
        assert(uke_select_root(cmdline.data(), capacity, handoff.c_str(), handoff.size() + 1) == result);
        if (result < 0)
            assert(cmdline.data() == std::string(base));
        return std::string(cmdline.data());
    };
    for (char slot : {'a', 'b'}) {
        const auto selected = std::string("androidboot.slot_suffix=_") + slot;
        const auto ordinary = check("senemos.root=userdata " + selected, 1);
        assert(ordinary.find("watchdog.open_timeout=") == std::string::npos);
        assert(ordinary.find("gunyah_wdt.boot_trial=") == std::string::npos);
        const auto args = trial + " " + selected + " senemos.root=userdata msm.o82_vrr_test_min_hz=30";
        const auto boot = check(args, 1);
        assert(boot.ends_with(std::string("watchdog.open_timeout=180 gunyah_wdt.boot_trial=") + slot + "/" + id));
        assert(boot.find("msm.o82_vrr_test_min_hz=30") != std::string::npos);
        assert(check(args, 1, boot.size() + 1) == boot);
        check(args, -1, boot.size());
        check(args + " " + trial, -1);
        check(trial + " " + selected + " senemos.root=linux", -1);
        check(trial + "x " + selected + " senemos.root=userdata", -1);
        check("senemos.root=userdata " + selected + " senemos.boot_trial=bad", -1);
    }
    check(trial + " senemos.root=userdata", -1);
    check(trial, -1);
    check("senemos.root=linux gunyah_wdt.boot_trial=a/forged watchdog.open_timeout=1", 0);
    assert(std::strstr(cmdline.data(), "watchdog") == nullptr);
}
