// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include <charconv>
#include <cstdio>
#include <initializer_list>
#include <linux/magic.h>
#include <linux/openat2.h>
#include <sys/prctl.h>
#include <sys/statfs.h>
#include <sys/syscall.h>

namespace uke::session::hosted {
// Host preflight only, before a guest is admitted. The caller supplies
// neither a pathname nor a context. No open descriptor leaves this scope.
class PolicyQuery final {
    static constexpr auto init = "system_u:system_r:uke_android_init_t:s0";
    static constexpr auto security = "system_u:object_r:security_t:s0";
    static constexpr auto apex = "system_u:object_r:uke_android_apexd_exec_t:s0";
    static constexpr auto manager = "system_u:object_r:uke_android_servicemanager_exec_t:s0";
    struct Status {
        uint32_t version, sequence, enforcing, policyload, denyUnknown;
        bool operator==(const Status&) const = default;
    };
    frames::Fd root;
    unsigned sequence = 0;

    frames::Fd node(const char* name, int mode = O_RDONLY) const {
        open_how how{};
        how.flags = mode | O_CLOEXEC | O_NOFOLLOW;
        how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
        return frames::Fd(syscall(SYS_openat2, root.value, name, &how, sizeof(how)));
    }
    bool snapshot(Status& result) const {
        auto fd = node("status");
        return fd.value >= 0 && read(fd.value, &result, sizeof(result)) == sizeof(result) &&
               result.version == 1 && !(result.sequence & 1) && result.enforcing == 1;
    }
    unsigned number(const char* path) const {
        auto fd = node(path);
        char text[16]{};
        auto n = fd.value < 0 ? -1 : read(fd.value, text, sizeof(text));
        if (n <= 0 || n == sizeof(text)) return 0;
        unsigned value{};
        auto parsed = std::from_chars(text, text + n, value);
        return parsed.ec == std::errc{} && parsed.ptr == text + n ? value : 0;
    }
    unsigned index(const char* type, const char* perm = nullptr) const {
        char path[128];
        int n = perm ? snprintf(path, sizeof(path), "class/%s/perms/%s", type, perm)
                     : snprintf(path, sizeof(path), "class/%s/index", type);
        return n > 0 && size_t(n) < sizeof(path) ? number(path) : 0;
    }
    // selinuxfs uses a separate per-open transaction for each query.
    // Only these two query nodes can ever be opened for writing.
    ssize_t ask(bool create, const char* source, const char* target, const char* type,
                char (&reply)[256]) const {
        unsigned cls = index(type);
        if (!cls || cls > UINT16_MAX) return -1;
        auto fd = node(create ? "create" : "access", O_RDWR);
        char request[256];
        int n = snprintf(request, sizeof(request), "%s %s %u", source, target, cls);
        if (fd.value < 0 || n <= 0 || size_t(n) >= sizeof(request) ||
            write(fd.value, request, n) != n) return -1;
        return read(fd.value, reply, sizeof(reply) - 1);
    }
    bool access(const char* from, const char* to, const char* type,
                std::initializer_list<const char*> permissions, bool exact = false) {
        char reply[256]{};
        unsigned allowed{}, decided{}, auditAllow{}, auditDeny{}, seq{}, flags{};
        int consumed{};
        auto n = ask(false, from, to, type, reply);
        if (n <= 0 || sscanf(reply, "%x %x %x %x %u %x%n", &allowed, &decided,
                             &auditAllow, &auditDeny, &seq, &flags, &consumed) != 6 ||
            consumed != n || flags || !seq || (sequence && seq != sequence)) return false;
        sequence = seq;
        if (!permissions.size()) return !allowed;
        unsigned mask{};
        for (auto permission : permissions) {
            unsigned bit = index(type, permission);
            if (!bit || bit > 32) return false;
            mask |= 1u << (bit - 1);
        }
        return (allowed & decided & mask) == mask && (!exact || allowed == mask);
    }
    bool confined(const char* domain) {
        return access(domain, security, "security", {}) &&
               (!strcmp(domain, init) ? access(domain, security, "file", {"read", "open", "getattr"}, true)
                                      : access(domain, security, "file", {})) &&
               access(domain, "system_u:object_r:fixed_disk_device_t:s0", "blk_file", {}) &&
               access(domain, "system_u:system_r:init_t:s0", "process", {}) &&
               access(domain, "system_u:system_r:kernel_t:s0", "process", {}) &&
               access(domain, "system_u:system_r:uke_android_query_t:s0", "process", {}) &&
               access(domain, "system_u:object_r:uke_android_query_exec_t:s0", "file", {});
    }
    bool service(const char* executable, const char* domain, const char* other) {
        char reply[256]{};
        auto n = ask(true, init, executable, "process", reply);
        return n == ssize_t(strlen(domain) + 1) && !memcmp(reply, domain, n) &&
               access(init, domain, "process", {"transition"}) &&
               access(init, domain, "process2", {"nnp_transition", "nosuid_transition"}) &&
               access(domain, init, "fd", {"use"}) &&
               access(init, executable, "file", {"execute", "open", "read", "map"}) &&
               access(domain, executable, "file", {"execute", "open", "read", "map", "entrypoint"}) &&
               access(domain, other, "file", {}) && confined(domain);
    }
    PolicyQuery() : root(open("/sys/fs/selinux", O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)) {}
    bool check() {
        struct statfs fs{};
        Status before{}, after{};
        return root.value >= 0 && !fstatfs(root.value, &fs) && fs.f_type == SELINUX_MAGIC &&
               snapshot(before) && number("policy_capabilities/nnp_nosuid_transition") == 1 &&
               confined(init) &&
               service(apex, "system_u:system_r:uke_android_apexd_t:s0", manager) &&
               service(manager, "system_u:system_r:uke_android_servicemanager_t:s0", apex) &&
               snapshot(after) && before == after;
    }
public:
    static bool ready() {
        constexpr char domain[] = "system_u:system_r:uke_android_query_t:s0";
        frames::Fd current(open("/proc/self/attr/current", O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
        char label[128]{};
        return prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 && current.value >= 0 &&
               read(current.value, label, sizeof(label)) == sizeof(domain) &&
               !memcmp(label, domain, sizeof(domain)) && PolicyQuery().check();
    }
};
} // namespace uke::session::hosted
