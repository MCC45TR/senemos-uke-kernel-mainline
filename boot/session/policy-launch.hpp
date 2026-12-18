// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include "android/uke-policy-channel.hpp"
#include <linux/close_range.h>
#include <sys/prctl.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <sys/xattr.h>

namespace uke::session::hosted {
// Single-threaded Fedora broker only. Execute the pinned, installed
// helper in its own domain. The optional control socket carries only
// the endpoint created by the helper after successful preflight.
inline pid_t launchPolicyQuery(int control) {
    constexpr char expected[] = "system_u:object_r:uke_android_query_exec_t:s0";
    constexpr auto path = "/usr/libexec/uke-android-policy-query";
    frames::Fd executable(open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));
    struct stat st{};
    char context[128]{};
    if (executable.value < 3 || fstat(executable.value, &st) || !S_ISREG(st.st_mode) ||
        st.st_uid || st.st_gid || (st.st_mode & 07022) || !(st.st_mode & 0100) ||
        fgetxattr(executable.value, "security.selinux", context, sizeof(context)) != sizeof(expected) ||
        memcmp(context, expected, sizeof(expected))) return -1;
    pid_t pid = fork();
    if (!pid) {
        char name[] = "uke-android-policy-query";
        char mode[] = "--bootstrap";
        char* args[] = {name, control < 0 ? nullptr : mode, nullptr};
        char* env[] = {nullptr};
        int null = open("/dev/null", O_RDWR | O_NOFOLLOW | O_CLOEXEC);
        if (null < 3 || fstat(null, &st) || !S_ISCHR(st.st_mode) || st.st_rdev != makedev(1, 3) ||
            dup2(control < 0 ? null : control, 0) != 0 || dup2(null, 1) != 1 || dup2(null, 2) != 2 ||
            close_range(3, ~0U, CLOSE_RANGE_CLOEXEC) ||
            prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(126);
        alarm(control < 0 ? 5 : 35);
        execveat(executable.value, "", args, env, AT_EMPTY_PATH);
        _exit(126);
    }
    return pid;
}

inline bool awaitPolicyQuery(pid_t pid) {
    if (pid <= 0) return false;
    int status{};
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
    return waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

inline bool policyPreflight() {
    return awaitPolicyQuery(launchPolicyQuery(-1));
}

class PolicyChannel final {
    frames::Fd endpoint;
    pid_t helper = -1;
public:
    PolicyChannel() = default;
    PolicyChannel(const PolicyChannel&) = delete;
    PolicyChannel& operator=(const PolicyChannel&) = delete;
    ~PolicyChannel() { finish(); }
    bool begin() {
        int pair[2];
        if (helper > 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return false;
        frames::Fd owner(pair[0]), child(pair[1]);
        helper = launchPolicyQuery(child.value);
        child.reset();
        pollfd wait{owner.value, POLLIN, 0};
        decision::Offer offer{};
        if (helper <= 0 || poll(&wait, 1, 5000) != 1 || !(wait.revents & POLLIN) ||
            !frames::receive(owner.value, offer, endpoint) || !decision::peer(endpoint.value))
            return false;
        endpoint.reset(fcntl(endpoint.value, F_DUPFD_CLOEXEC, decision::slot + 1));
        return endpoint.value >= 0;
    }
    // Called after clone and before the trusted bootstrap callback.
    bool exportToChild() const {
        return endpoint.value >= 3 && fcntl(decision::slot, F_GETFD) < 0 && errno == EBADF &&
               dup2(endpoint.value, decision::slot) == decision::slot;
    }
    bool finish() {
        endpoint.reset();
        auto pid = helper;
        helper = -1;
        return awaitPolicyQuery(pid);
    }
};
} // namespace uke::session::hosted
