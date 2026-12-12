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
    inputs[tcp] = "cubic\n";
    inputs.erase(pm);
    axion::select_policy(read, write, [] { throw std::runtime_error("fixture load failure"); });
    assert(writes == 3 && inputs[tcp] == "cubic\n");
}
