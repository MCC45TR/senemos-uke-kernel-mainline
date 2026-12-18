// SPDX-License-Identifier: MIT
#pragma once

#include <selinux/selinux.h>
#include <string.h>

namespace uke::session::hosted {
// The session shares the kernel's active policy. Require enforcement
// and real service transitions before starting the property service.
// Never install a second policy or change the host enforcement state.
class Policy {
    struct Context {
        char* value = nullptr;
        Context() = default;
        Context(const Context&) = delete;
        Context& operator=(const Context&) = delete;
        ~Context() { if (value) freecon(value); }
    };

    static bool service(const char* current, const char* binary, security_class_t process,
                        const char* executable, const char* destination) {
        Context file, next;
        return getfilecon(binary, &file.value) > 0 && file.value &&
               !strcmp(file.value, executable) &&
               !security_compute_create(current, file.value, process, &next.value) &&
               next.value && !strcmp(next.value, destination) &&
               !selinux_check_access(current, next.value, "process", "transition", nullptr) &&
               !selinux_check_access(current, next.value, "process2", "nnp_transition", nullptr) &&
               !selinux_check_access(current, next.value, "process2", "nosuid_transition", nullptr) &&
               !selinux_check_access(next.value, current, "fd", "use", nullptr) &&
               !selinux_check_access(current, file.value, "file", "execute", nullptr) &&
               !selinux_check_access(next.value, file.value, "file", "entrypoint", nullptr);
    }
public:
    static bool ready() {
        if (is_selinux_enabled() != 1 || security_getenforce() != 1) return false;
        Context current;
        auto process = string_to_security_class("process");
        return process && string_to_security_class("process2") &&
               !getcon(&current.value) && current.value &&
               !strcmp(current.value, "system_u:system_r:uke_android_init_t:s0") &&
               service(current.value, "/system/bin/apexd", process,
                       "system_u:object_r:uke_android_apexd_exec_t:s0",
                       "system_u:system_r:uke_android_apexd_t:s0") &&
               service(current.value, "/system/bin/servicemanager", process,
                       "system_u:object_r:uke_android_servicemanager_exec_t:s0",
                       "system_u:system_r:uke_android_servicemanager_t:s0") &&
               security_getenforce() == 1;
    }
};
} // namespace uke::session::hosted
