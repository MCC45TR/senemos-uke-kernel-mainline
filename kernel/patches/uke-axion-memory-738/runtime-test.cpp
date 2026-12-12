// SPDX-License-Identifier: MIT
#include <cassert>
#include <charconv>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include "axion-runtime.h"

int main()
{
    const std::map<std::string, std::string> valid{
        {"disk/queue/crypto/hw_wrapped_keys", "supported\n"},
        {"disk/queue/crypto/modes/AES-256-XTS", "0x1fe00\n"},
        {"disk/queue/crypto/max_dun_bits", "64\n"},
        {"disk/queue/crypto/num_keyslots", "64\n"},
    };
    auto inputs = valid;
    const auto read = [&](auto path) { return inputs.at(path); };
    axion::require_ice("disk", read);
    for (const auto& [name, value] : valid) {
        for (const auto* invalid : {"", "0\n", "0x200\n", "not supported\n", "1\nextra", "4294967296\n"}) {
            inputs[name] = invalid;
            try {
                axion::require_ice("disk", read);
                assert(false);
            } catch (const std::runtime_error&) {}
        }
        inputs[name] = value;
    }
    inputs["disk/queue/crypto/max_dun_bits"] = "32\n";
    try {
        axion::require_ice("disk", read);
        assert(false);
    } catch (const std::runtime_error&) {}
    inputs.clear();
    const auto tee = [&](const auto& path) {
        return inputs.contains(path) ? inputs.at(path) : std::string{};
    };
    const auto reject = [&] {
        try {
            axion::require_qtee(tee);
            assert(false);
        } catch (const std::runtime_error&) {}
    };
    reject();
    inputs["/sys/class/tee/tee0/implementation_id"] = "1\n";
    inputs["/sys/class/tee/tee7/implementation_id"] = "4\nextra";
    reject();
    inputs["/sys/class/tee/tee7/implementation_id"] = "4\n";
    axion::require_qtee(tee);
    inputs["/sys/class/tee/tee15/implementation_id"] = "4\n";
    reject();
    const char *lru = "/sys/kernel/mm/lru_gen/enabled";
    const char *pm = "/sys/power/pm_async";
    const char *tcp = "/proc/sys/net/ipv4/tcp_congestion_control";
    inputs = {{lru, "0x0000\n"}, {pm, "1\n"}, {tcp, "cubic\n"}};
    int loads = 0, writes = 0;
    const auto write = [&](auto path, std::string_view value) {
        ++writes;
        inputs.at(path) = value == "3\n" ? "0x0003\n" : std::string(value);
    };
    axion::select_policy(read, write, [&] { ++loads; });
    assert(inputs[lru] == "0x0003\n" && inputs[pm] == "0\n" && inputs[tcp] == "bbr\n");
    inputs[lru] = "0x0001\n";
    inputs[tcp] = "reno\n";
    axion::select_policy(read, write, [&] { ++loads; });
    assert(writes == 3 && loads == 1);
    const char *driver = "/sys/devices/system/cpu/cpuidle/current_driver";
    const char *available = "/sys/devices/system/cpu/cpuidle/available_governors";
    const char *governor = "/sys/devices/system/cpu/cpuidle/current_governor";
    inputs[driver] = "psci_idle\n";
    inputs[available] = "menu teo \n";
    inputs[governor] = "menu\n";
    axion::select_policy(read, write, [] {});
    assert(writes == 3);
    for (const auto* wrong : {"menu \n", "menu teo2 \n", "menu teo ", "menu otherteo \n"}) {
        inputs[available] = wrong;
        axion::select_policy(read, write, [] {}, true);
        assert(writes == 3);
    }
    inputs[available] = "menu teo \n";
    inputs[driver] = "other\n";
    axion::select_policy(read, write, [] {}, true);
    assert(writes == 3);
    inputs[driver] = "psci_idle\n";
    inputs[governor] = "ladder\n";
    axion::select_policy(read, write, [] {}, true);
    assert(writes == 3);
    inputs[governor] = "menu\n";
    axion::select_policy(read, write, [] {}, true);
    axion::select_policy(read, write, [] {}, true);
    assert(writes == 4 && inputs[governor] == "teo\n");
    inputs[tcp] = "cubic\n";
    inputs.erase(pm);
    axion::select_policy(read, write, [] { throw std::runtime_error("fixture load failure"); });
    assert(writes == 4 && inputs[tcp] == "cubic\n");
}
