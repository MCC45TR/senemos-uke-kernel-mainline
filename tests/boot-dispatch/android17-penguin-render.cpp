// SPDX-License-Identifier: MIT
// PC-only offline access-vector checks against the actual Android binary policy.
#include <sepol/policydb/services.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

void check_platform(bool identity, bool minors);

static sepol_security_id_t sid(const std::string& context) {
    sepol_security_id_t result = 0;
    if (sepol_context_to_sid(context.c_str(), context.size() + 1, &result) || !result)
        throw std::runtime_error("Unknown context " + context);
    return result;
}

static std::string sysfs(const std::string& path, const char* kind, const std::string& type) {
    sepol_security_class_t cls{};
    sepol_security_id_t found{};
    const auto label = "u:object_r:" + type + ":s0";
    if (sepol_string_to_security_class(kind, &cls) ||
        sepol_genfs_sid("sysfs", path.c_str(), cls, &found) || found != sid(label))
        throw std::runtime_error("sysfs " + path + " " + kind + " expected " + type);
    return label;
}

static bool granted(const std::string& domain, const std::string& label,
                    const char* kind, const char* access) {
    sepol_security_class_t cls{};
    sepol_access_vector_t bit{};
    sepol_av_decision result{};
    if (sepol_string_to_security_class(kind, &cls) ||
        sepol_string_to_av_perm(cls, access, &bit) || !bit ||
        sepol_compute_av(sid("u:r:" + domain + ":s0"), sid(label), cls, bit, &result))
        throw std::runtime_error("Failed access-vector query");
    return (result.allowed & bit) == bit;
}

static void expect(const std::string& domain, const std::string& label,
                   const char* kind, const char* access, bool allowed) {
    if (granted(domain, label, kind, access) != allowed) {
        throw std::runtime_error(domain + " " + label + " " + kind + " " + access);
    }
}

int main(int argc, char** argv) try {
    if (argc != 6) return 2;
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<char> policy(std::istreambuf_iterator<char>(file), {});
    if (policy.empty() || sepol_load_policy(policy.data(), policy.size())) return 2;
    const std::string directory = argv[2], render = argv[3], primary = argv[4];
    const bool original = std::string(argv[5]) == "framework";
    if (!original && std::string(argv[5]) != "vendor") return 2;
    // /sys/dev/char/226:128/device resolves to the platform GPU.
    const std::string gpu = "/devices/platform/soc/3d00000.qcom,kgsl-3d0";
    const auto type = original ? "sysfs" : "sysfs_gpu";
    const auto identity = sysfs(gpu + "/uevent", "file", type);
    const auto minors = sysfs(gpu + "/drm", "dir", type);
    const auto parent = sysfs(gpu, "dir", "sysfs");
    const auto link = sysfs(gpu + "/subsystem", "lnk_file", "sysfs");
    sysfs("/dev/char/226:128", "lnk_file", "sysfs");
    sysfs(gpu + "/drm/renderD128/device", "lnk_file", "sysfs");
    sysfs(gpu + "/drm/renderD128/uevent", "file", "sysfs");
    sysfs(gpu + "/power/control", "file", "sysfs");
    for (const std::string domain : {"surfaceflinger", "bootanim", "hal_graphics_allocator_default",
                                     "hal_graphics_composer_default", "untrusted_app"}) {
        for (auto permission : {"search", "read", "open"})
            expect(domain, directory, "dir", permission, true);
        for (auto permission : {"getattr", "open", "read", "write", "map", "ioctl"})
            expect(domain, render, "chr_file", permission, true);
        expect(domain, parent, "dir", "search", true);
        expect(domain, link, "lnk_file", "read", true);
        expect(domain, minors, "dir", "getattr", true);
        expect(domain, minors, "dir", "search", true);
        const bool visible = !original || domain == "hal_graphics_composer_default";
        for (auto permission : {"open", "read"}) {
            expect(domain, identity, "file", permission, visible);
            expect(domain, minors, "dir", permission, visible);
        }
        expect(domain, identity, "file", "write", false);
    }
    for (auto domain : {"bootanim", "hal_graphics_allocator_default", "untrusted_app", "isolated_app"})
        expect(domain, primary, "chr_file", "open", false);
    expect("isolated_app", render, "chr_file", "open", false);
    expect("isolated_app", identity, "file", "read", false);
    expect("isolated_app", minors, "dir", "read", false);
    expect("hal_graphics_composer_default", primary, "chr_file", "open", true);
    // Ordinary app processes can see the render node but not the two
    // primary nodes. Drive libdrm with their actual policy decisions.
    expect("untrusted_app", primary, "chr_file", "getattr", false);
    check_platform(granted("untrusted_app", identity, "file", "read"),
                   granted("untrusted_app", minors, "dir", "read"));
    check_platform(false, true);
    check_platform(true, false);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Unexpected Android policy decision for " << e.what() << '\n';
    return 1;
}
