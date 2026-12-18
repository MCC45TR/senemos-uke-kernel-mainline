// SPDX-License-Identifier: MIT
// Run with the PenguinOS bootstrap linker and libselinux in a diskless VM.
#include "uke-hosted-policy.hpp"
#include <fcntl.h>
#include <initializer_list>
#include <sys/prctl.h>
#include <unistd.h>

static bool label(const char* file, const char* expected) {
    char* actual = nullptr;
    int rc = file ? lgetfilecon(file, &actual) : getcon(&actual);
    bool match = rc >= 0 && actual && !strcmp(expected, actual);
    if (actual) freecon(actual);
    return match;
}

int main(int argc, char** argv) {
    if (getpid() != 1 || getppid() || getuid() || getgid() ||
        prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return 41;
    if (!label(nullptr, "system_u:system_r:uke_android_init_t:s0")) return 42;
    if (!label("/system/bin/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0")) return 43;
    if (!label("/system/bin/servicemanager",
               "system_u:object_r:uke_android_servicemanager_exec_t:s0")) return 44;
    if (argc == 2 && !strcmp(argv[1], "incomplete")) {
        if (uke::session::hosted::Policy::readView() || is_selinux_enabled()) return 53;
        return 52;
    }
    if (argc == 2 && !strcmp(argv[1], "gate")) {
        if (uke::session::hosted::Policy::ready() || is_selinux_enabled() != 1 ||
            security_getenforce() != 1) return 49;
        return 50;
    }
    if (!uke::session::hosted::Policy::readView()) return 45;
    if (security_getenforce() != 1 || !is_selinux_enabled()) return 46;
    for (const char* node : {"/sys/fs/selinux/load", "/sys/fs/selinux/policy",
                             "/sys/fs/selinux/create", "/sys/fs/selinux/access",
                             "/sys/fs/selinux/commit_pending_bools", "/sys/devices"}) {
        struct stat st{};
        if (!lstat(node, &st) || errno != ENOENT) return 47;
    }
    if (open("/sys/fs/selinux/enforce", O_WRONLY | O_CLOEXEC) >= 0) return 48;
    char* dest = nullptr;
    if (!security_compute_create("system_u:system_r:uke_android_init_t:s0",
                                 "system_u:object_r:uke_android_apexd_exec_t:s0",
                                 string_to_security_class("process"), &dest) ||
        errno != ENOENT || dest) return 51;
    return 40;
}
