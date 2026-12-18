// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include <linux/close_range.h>
#include <sys/prctl.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <sys/xattr.h>

namespace uke::session::hosted {
// Single-threaded Fedora broker only. Execute the pinned, installed
// helper in its own domain. No guest parameters, I/O or environment.
inline bool policyPreflight() {
    constexpr char expected[] = "system_u:object_r:uke_android_query_exec_t:s0";
    constexpr auto path = "/usr/libexec/uke-android-policy-query";
    frames::Fd executable(open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));
    struct stat st{};
    char context[128]{};
    if (executable.value < 3 || fstat(executable.value, &st) || !S_ISREG(st.st_mode) ||
        st.st_uid || st.st_gid || (st.st_mode & 07022) || !(st.st_mode & 0100) ||
        fgetxattr(executable.value, "security.selinux", context, sizeof(context)) != sizeof(expected) ||
        memcmp(context, expected, sizeof(expected))) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (!pid) {
        char name[] = "uke-android-policy-query";
        char* args[] = {name, nullptr};
        char* env[] = {nullptr};
        int null = open("/dev/null", O_RDWR | O_NOFOLLOW | O_CLOEXEC);
        if (null < 3 || fstat(null, &st) || !S_ISCHR(st.st_mode) || st.st_rdev != makedev(1, 3) ||
            dup2(null, 0) != 0 || dup2(null, 1) != 1 || dup2(null, 2) != 2 ||
            close_range(3, ~0U, CLOSE_RANGE_CLOEXEC) ||
            prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(126);
        alarm(5);
        execveat(executable.value, "", args, env, AT_EMPTY_PATH);
        _exit(126);
    }
    int status{};
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
    return waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
} // namespace uke::session::hosted
