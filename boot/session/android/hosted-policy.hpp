// SPDX-License-Identifier: MIT
#pragma once
#include "uke-policy-channel.hpp"

#include <dirent.h>
#include <errno.h>
#include <linux/magic.h>
#include <selinux/selinux.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/prctl.h>

namespace uke::session::hosted {
// The session shares the kernel's active policy. Require enforcement
// and real service transitions before starting the property service.
// Never install a second policy or change the host enforcement state.
class Policy {
    static inline decision::Reply approved{};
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

    static bool labelled(const char* binary, const char* executable) {
        Context file;
        return lgetfilecon(binary, &file.value) > 0 && file.value &&
               !strcmp(file.value, executable);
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
private:
    static bool verify(uint32_t stage, decision::Reply& result) {
        Context current;
        return getpid() == 1 && !getppid() && !getuid() && !geteuid() &&
               prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 && readView() &&
               !getcon(&current.value) && current.value &&
               !strcmp(current.value, "system_u:system_r:uke_android_init_t:s0") &&
               labelled("/system/bin/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0") &&
               labelled("/system/bin/servicemanager", "system_u:object_r:uke_android_servicemanager_exec_t:s0") &&
               decision::request(stage, "system_u:system_r:uke_android_apexd_t:s0",
                                 "system_u:system_r:uke_android_servicemanager_t:s0", result) &&
               security_getenforce() == 1;
    }
public:
    static bool ready() {
        decision::Reply result{};
        if (verify(decision::checkBootstrap, result)) return true;
        close(decision::slot);
        return false;
    }
    static bool resume() {
        decision::Reply result{};
        const bool ok = verify(decision::checkSecond, result);
        if (close(decision::slot) || !ok) return false;
        approved = result;
        return true;
    }
    static bool hosted() { return approved.avSequence != 0; }

    // Forked init child, immediately before exec. A one-use socket binds
    // the two preflight permissions to this process and policy generation.
    static bool prepareExec(const char* path) {
        if (!hosted()) return true;
        if (!path || getppid() != 1 || getenv("UKE_MANAGER_STATUS_FD")) return false;
        if (!strcmp(path, "/system/bin/apexd")) return true;
        decision::Status now{};
        if (strcmp(path, "/system/bin/servicemanager") || !decision::snapshot(now) ||
            now != approved.request.status) return false;
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return false;
        char fd[24];
        snprintf(fd, sizeof(fd), "%d", pair[1]);
        bool ok = pair[1] >= 3 &&
                  send(pair[0], &now, sizeof(now), MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(now) &&
                  !fcntl(pair[1], F_SETFD, 0) && !setenv("UKE_MANAGER_STATUS_FD", fd, 1);
        close(pair[0]);
        if (!ok) close(pair[1]);
        return ok;
    }

    // Used only by the resumed init process. The kernel still checks
    // the actual transition on exec. A policy change requires a new boot.
    static const char* serviceContext(const char* path) {
        if (!hosted() || getpid() != 1 || !path) return nullptr;
        Context current;
        if (getcon(&current.value) || !current.value ||
            strcmp(current.value, "system_u:system_r:uke_android_init_t:s0")) return nullptr;
        const char* context = nullptr;
        if (!strcmp(path, "/system/bin/apexd") &&
            labelled(path, "system_u:object_r:uke_android_apexd_exec_t:s0"))
            context = approved.apex;
        if (!strcmp(path, "/system/bin/servicemanager") &&
            labelled(path, "system_u:object_r:uke_android_servicemanager_exec_t:s0"))
            context = approved.manager;
        decision::Status now{};
        return context && security_getenforce() == 1 && decision::snapshot(now) &&
               now == approved.request.status ? context : nullptr;
    }
};
} // namespace uke::session::hosted
