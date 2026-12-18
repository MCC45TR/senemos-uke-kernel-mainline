// SPDX-License-Identifier: MIT
#pragma once

#include <dirent.h>
#include <errno.h>
#include <linux/magic.h>
#include <selinux/selinux.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>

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

    static bool restricted(const char* path, unsigned long magic, bool directory) {
        constexpr auto flags = ST_RDONLY | ST_NOSUID | ST_NOEXEC | ST_NODEV;
        struct stat st{};
        struct statfs fs{};
        struct statvfs vfs{};
        return !lstat(path, &st) && (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) &&
               !statfs(path, &fs) && fs.f_type == magic && !statvfs(path, &vfs) &&
               (vfs.f_flag & flags) == flags;
    }

    static bool service(const char* current, const char* binary, security_class_t process,
                        const char* executable, const char* destination) {
        Context file, next;
        return lgetfilecon(binary, &file.value) > 0 && file.value &&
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
    // libselinux normally auto-discovers a writable selinuxfs root.
    // Point it at the broker's read-only subset for this exec only.
    static bool readView() {
        constexpr auto base = "/sys/fs/selinux";
        if (is_selinux_enabled() || !restricted(base, TMPFS_MAGIC, true) ||
            !restricted("/sys/fs/selinux/enforce", SELINUX_MAGIC, false) ||
            !restricted("/sys/fs/selinux/status", SELINUX_MAGIC, false) ||
            !restricted("/sys/fs/selinux/class", SELINUX_MAGIC, true) ||
            !restricted("/sys/fs/selinux/deny_unknown", SELINUX_MAGIC, false) ||
            !restricted("/sys/fs/selinux/mls", SELINUX_MAGIC, false)) return false;
        DIR* dir = opendir(base);
        if (!dir) return false;
        size_t count{};
        errno = 0;
        while (readdir(dir)) ++count;
        const bool exact = !errno && count == 7;
        closedir(dir);
        if (!exact) return false;
        set_selinuxmnt(base);
        return is_selinux_enabled() == 1 && security_getenforce() == 1 &&
               string_to_security_class("process") && string_to_security_class("process2") &&
               string_to_security_class("file") && string_to_security_class("fd");
    }
    static bool ready() {
        if (!readView()) return false;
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
