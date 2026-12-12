// SPDX-License-Identifier: MIT
// The shared boot adapter includes this after authenticating its inputs.
#ifndef UKE_AXION_RUNTIME_H
#define UKE_AXION_RUNTIME_H

#include <linux/tee.h>

namespace axion {
inline unsigned number(std::string_view text, int base = 10)
{
    if (!text.ends_with('\n'))
        throw std::runtime_error("incomplete ICE attribute");
    text.remove_suffix(1);
    if (base == 16 && text.starts_with("0x"))
        text.remove_prefix(2);
    unsigned value{};
    const auto end = text.data() + text.size();
    auto [next, error] = std::from_chars(text.data(), end, value, base);
    if (error != std::errc{} || next != end)
        throw std::runtime_error("invalid ICE attribute");
    return value;
}

template <class Read>
void require_ice(const std::string& disk, Read read)
{
    // Use the registered userdata partition's parent, never a guessed LUN.
    const auto root = disk + "/queue/crypto/";
    if (read(root + "hw_wrapped_keys") != "supported\n" ||
        !(number(read(root + "modes/AES-256-XTS"), 16) & 4096u) ||
        number(read(root + "max_dun_bits")) < 64 ||
        !number(read(root + "num_keyslots")))
        throw std::runtime_error("userdata requires 4 KiB AES-XTS with hardware-wrapped keys");
}

// Only check registration here. The signed listener and clients verify the
// character device, TEE_IOC_VERSION and OBJREF on the descriptor they use.
template <class Read>
void require_qtee(Read read)
{
    unsigned providers = 0;
    const auto qtee = std::to_string(TEE_IMPL_ID_QTEE) + "\n";
    for (unsigned slot = 0; slot < 16; ++slot) {
        const auto path = "/sys/class/tee/tee" + std::to_string(slot) + "/implementation_id";
        if (read(path) == qtee)
            ++providers;
    }
    if (providers != 1)
        throw std::runtime_error("Android requires a unique Qualcomm TEE client");
}

// Optional, volatile tuning applies only at the Android switch-root. Keep
// previously selected policies and do not make missing tuning fatal to boot.
template <class Read, class Write, class Load>
void select_policy(Read read, Write write, Load load, bool gms = false)
{
    auto apply = [&](const char* path, std::string_view before, std::string_view value,
                     std::string_view expected, bool network = false) {
        try {
            if (read(path) != before)
                return;
            if (network)
                load();
            write(path, value);
            if (read(path) != expected)
                throw std::runtime_error("unexpected readback");
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Android optional policy %s: %s\n", path, error.what());
        }
    };
    // TEO uses the idle states provided by PSCI. Do not change suspend,
    // voltage or firmware-owned thresholds. Keep non-default governors.
    if (gms) {
        try {
            if (read("/sys/devices/system/cpu/cpuidle/current_driver") == "psci_idle\n") {
                const auto available = read("/sys/devices/system/cpu/cpuidle/available_governors");
                if (available.ends_with('\n') &&
                    (" " + available).find(" teo ") != std::string::npos)
                    apply("/sys/devices/system/cpu/cpuidle/current_governor", "menu\n", "teo\n", "teo\n");
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Android cpuidle discovery: %s\n", error.what());
        }
    }
    apply("/sys/kernel/mm/lru_gen/enabled", "0x0000\n", "3\n", "0x0003\n");
    apply("/sys/power/pm_async", "1\n", "0\n", "0\n");
    apply("/proc/sys/net/ipv4/tcp_congestion_control", "cubic\n", "bbr\n", "bbr\n", true);
}
} // namespace axion
#endif
