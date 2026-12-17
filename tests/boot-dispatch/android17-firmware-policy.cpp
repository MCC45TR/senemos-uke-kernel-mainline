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

static bool sysfsLabel(const char* path, const char* kind, const char* context) {
    sepol_security_class_t category{};
    sepol_security_id_t actual{}, expected{};
    if (sepol_string_to_security_class(kind, &category) ||
        sepol_genfs_sid("sysfs", path, category, &actual) ||
        sepol_context_to_sid(context, std::strlen(context) + 1, &expected) ||
        !expected || expected != actual) {
        std::fprintf(stderr, "Expected %s on /sys%s\n", context, path);
        return false;
    }
    return true;
}

static int checkQtee() {
    constexpr auto listener = "u:r:tee:s0";
    constexpr auto sys = "u:object_r:vendor_sysfs_uke_tee:s0";
    constexpr auto wake = "u:object_r:sysfs_wake_lock:s0";
    constexpr auto prop = "u:object_r:vendor_tee_listener_prop:s0";
    constexpr auto endpoint = "u:object_r:tee_device:s0";
    if (!sysfsLabel("/power/wake_lock", "file", wake) ||
        !sysfsLabel("/power/wake_unlock", "file", wake) ||
        !sysfsLabel("/class/tee", "dir", sys) ||
        !sysfsLabel("/class/tee/tee0", "lnk_file", sys) ||
        !sysfsLabel("/devices/virtual/tee/tee0/implementation_id", "file", sys)) return 1;
    for (auto domain : {listener, "u:r:vendor_hal_keymint_qti:s0",
                        "u:r:vendor_hal_gatekeeper_qti:s0", "u:r:untrusted_app:s0",
                        "u:r:isolated_app:s0"}) {
        const bool daemon = !std::strcmp(domain, listener);
        const bool client = daemon || std::strstr(domain, "vendor_hal_");
        for (auto op : {"open", "read", "write", "ioctl"}) {
            if (!expect(domain, endpoint, "chr_file", op, client) ||
                !expect(domain, "u:object_r:vendor_ssd_block_device:s0", "blk_file", op, daemon))
                return 1;
            for (auto dev : {"u:object_r:vendor_bsg_device:s0", "u:object_r:vendor_ufs_lun4_bsg_device:s0"})
                if (!expect(domain, dev, "chr_file", op, daemon)) return 1;
        }
        if (!expect(domain, prop, "property_service", "set", daemon) ||
            !expect(domain, sys, "file", "write", false) ||
            !expect(domain, sys, "file", "read", client) ||
            !expect(domain, sys, "dir", "read", client) ||
            !expect(domain, wake, "file", "write", daemon)) return 1;
        if (!client) continue;
        if (!expect(domain, sys, "dir", "open", true) ||
            !expect(domain, sys, "dir", "search", true) ||
            !expect(domain, sys, "lnk_file", "read", true) ||
            !expect(domain, sys, "file", "open", true) ||
            !expect(domain, endpoint, "chr_file", "getattr", true) ||
            !expect(domain, prop, "file", "read", true)) return 1;
    }
    if (!expect(listener, wake, "file", "open", true) ||
        !expect(listener, wake, "file", "append", true) ||
        !expect(listener, listener, "capability2", "block_suspend", true) ||
        !expect(listener, listener, "capability", "sys_rawio", true)) return 1;
    std::puts("PASS Android QTEE discovery, UFS listener and wakeup policy");
    return 0;
}

static int checkMinigbm() {
    constexpr auto vkms = "u:object_r:vendor_uke_vkms_device:s0";
    constexpr auto metadata = "u:object_r:hal_graphics_allocator_default_tmpfs:s0";
    constexpr auto allocator = "u:r:hal_graphics_allocator_default:s0";
    for (auto op : {"open", "read", "write", "ioctl", "map"})
        for (auto domain : {allocator, "u:r:shell:s0"})
            if (!expect(domain, vkms, "chr_file", op, true)) return 1;
    for (auto domain : {"u:r:surfaceflinger:s0", "u:r:untrusted_app:s0", "u:r:system_server:s0",
                        "u:r:hal_graphics_composer_default:s0", "u:r:shell:s0"}) {
        for (auto op : {"read", "write", "map", "getattr"})
            if (!expect(domain, metadata, "file", op, true)) return 1;
        for (auto op : {"open", "create", "execute"})
            if (!expect(domain, metadata, "file", op, false)) return 1;
    }
    if (!expect(allocator, "u:object_r:graphics_device:s0", "chr_file", "open", false) ||
        !expect("u:r:untrusted_app:s0", vkms, "chr_file", "open", false) ||
        !expect("u:r:isolated_app:s0", metadata, "file", "write", false)) return 1;
    std::puts("PASS allocator metadata transfer and guest VKMS restrictions");
    return 0;
}

int main(int argc, char** argv) {
    const bool minigbm = argc == 3 && !std::strcmp(argv[1], "--minigbm");
    const bool qtee = argc == 3 && !std::strcmp(argv[1], "--qtee");
    if (minigbm || qtee) ++argv;
    else if (argc != 2) return 2;
    auto* file = std::fopen(argv[1], "re");
    if (!file) return 1;
    const int status = sepol_set_policydb_from_file(file);
    std::fclose(file);
    if (status) return 1;
    if (qtee) return checkQtee();
    if (minigbm) return checkMinigbm();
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
