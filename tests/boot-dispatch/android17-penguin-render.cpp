// SPDX-License-Identifier: MIT
// PC-only offline access-vector checks against the actual Android binary policy.
#include <sepol/policydb/services.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

static sepol_security_id_t sid(const std::string& context) {
    sepol_security_id_t result = 0;
    if (sepol_context_to_sid(context.c_str(), context.size() + 1, &result) || !result)
        throw std::runtime_error("Unknown context " + context);
    return result;
}

static void expect(const std::string& domain, const std::string& label,
                   const char* kind, const char* access, bool allowed) {
    sepol_security_class_t cls{};
    sepol_access_vector_t bit{};
    sepol_av_decision result{};
    if (sepol_string_to_security_class(kind, &cls) ||
        sepol_string_to_av_perm(cls, access, &bit) || !bit ||
        sepol_compute_av(sid("u:r:" + domain + ":s0"), sid(label), cls, bit, &result) ||
        ((result.allowed & bit) == bit) != allowed) {
        throw std::runtime_error(domain + " " + label + " " + kind + " " + access);
    }
}

int main(int argc, char** argv) try {
    if (argc != 5) return 2;
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<char> policy(std::istreambuf_iterator<char>(file), {});
    if (policy.empty() || sepol_load_policy(policy.data(), policy.size())) return 2;
    const std::string directory = argv[2], render = argv[3], primary = argv[4];
    for (const std::string domain : {"surfaceflinger", "bootanim", "hal_graphics_allocator_default",
                                     "hal_graphics_composer_default", "untrusted_app"}) {
        for (auto permission : {"search", "read", "open"})
            expect(domain, directory, "dir", permission, true);
        for (auto permission : {"open", "read", "write", "map", "ioctl"})
            expect(domain, render, "chr_file", permission, true);
    }
    for (auto domain : {"bootanim", "hal_graphics_allocator_default", "untrusted_app", "isolated_app"})
        expect(domain, primary, "chr_file", "open", false);
    expect("isolated_app", render, "chr_file", "open", false);
    expect("hal_graphics_composer_default", primary, "chr_file", "open", true);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Unexpected Android policy decision for " << e.what() << '\n';
    return 1;
}
