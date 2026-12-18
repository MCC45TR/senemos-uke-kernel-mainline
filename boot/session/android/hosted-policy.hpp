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

    static bool service(const char* current, const char* binary, security_class_t process) {
        Context file, next;
        return getfilecon(binary, &file.value) > 0 && file.value &&
               !security_compute_create(current, file.value, process, &next.value) &&
               next.value && *next.value && strcmp(current, next.value) &&
               !selinux_check_access(current, next.value, "process", "transition", nullptr) &&
               !selinux_check_access(current, next.value, "process2", "nnp_transition", nullptr) &&
               !selinux_check_access(current, next.value, "process2", "nosuid_transition", nullptr) &&
               !selinux_check_access(next.value, file.value, "file", "entrypoint", nullptr);
    }
public:
    static bool ready() {
        if (is_selinux_enabled() != 1 || security_getenforce() != 1) return false;
        Context current;
        auto process = string_to_security_class("process");
        return process && string_to_security_class("process2") &&
               !getcon(&current.value) && current.value && *current.value &&
               service(current.value, "/system/bin/apexd", process) &&
               service(current.value, "/system/bin/servicemanager", process) &&
               security_getenforce() == 1;
    }
};
} // namespace uke::session::hosted
