// SPDX-License-Identifier: MIT
// PC only. Inspect an Android binary policy without loading it into the OS.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <sepol/sepol.h>
#include <sepol/policydb/services.h>

static bool expect(const char* source, const char* target, const char* cls, const char* permission,
                   bool expected) {
    sepol_security_id_t subject{}, object{};
    sepol_security_class_t category{};
    sepol_access_vector_t request{};
    sepol_av_decision result{};
    if (sepol_context_to_sid(source, std::strlen(source) + 1, &subject) ||
        sepol_context_to_sid(target, std::strlen(target) + 1, &object) ||
        sepol_string_to_security_class(cls, &category) ||
        sepol_string_to_av_perm(category, permission, &request) || !request ||
        sepol_compute_av(subject, object, category, request, &result) ||
        ((result.allowed & request) == request) != expected) {
        std::fprintf(stderr, "Expected %s for %s %s %s %s\n", expected ? "allow" : "deny",
                     source, target, cls, permission);
        return false;
    }
    return true;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    auto* file = std::fopen(argv[1], "re");
    if (!file) return 1;
    const int status = sepol_set_policydb_from_file(file);
    std::fclose(file);
    if (status) return 1;
    constexpr auto kernel = "u:r:kernel:s0";
    constexpr auto display = "u:object_r:vendor_uke_display_fw:s0";
    constexpr auto other = "u:object_r:vendor_firmware_file:s0";
    if (!expect(kernel, "u:object_r:vendor_file:s0", "dir", "search", true) ||
        !expect(kernel, other, "dir", "search", true) ||
        !expect(kernel, display, "system", "firmware_load", true) ||
        !expect(kernel, other, "system", "firmware_load", false) ||
        !expect(kernel, display, "system", "module_load", false)) return 1;
    for (auto op : {"getattr", "open", "read"})
        if (!expect(kernel, display, "file", op, true)) return 1;
    for (auto op : {"write", "execute"})
        if (!expect(kernel, display, "file", op, false)) return 1;
    for (auto who : {"u:r:init:s0", "u:r:vendor_init:s0", "u:r:vendor_modprobe:s0"})
        if (!expect(who, display, "system", "firmware_load", false)) return 1;
    std::puts("PASS Android kernel display firmware access and isolation");
    constexpr auto hal = "u:object_r:same_process_hal_file:s0";
    for (auto domain : {"u:r:surfaceflinger:s0", "u:r:untrusted_app:s0", "u:r:system_server:s0",
                        "u:r:platform_app:s0", "u:r:system_app:s0", "u:r:hal_graphics_composer_default:s0",
                        "u:r:hal_graphics_allocator_default:s0"}) {
        for (auto op : {"getattr", "open", "read", "map", "execute"})
            if (!expect(domain, hal, "file", op, true)) return 1;
        for (auto op : {"create", "write", "unlink", "append", "execute_no_trans"})
            if (!expect(domain, hal, "file", op, false)) return 1;
    }
    std::puts("PASS Android same-process HAL loading and write restrictions");
}
