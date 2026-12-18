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

static int invalidRequest(int code) {
    namespace d = uke::session::hosted::decision;
    if (!d::peer(d::slot) || !uke::session::hosted::Policy::readView()) return 71;
    if (code == 63) return close(d::slot) == 0 ? code : 72;
    d::Request sent{d::checkBootstrap, {}, {}};
    if (!d::snapshot(sent.status) || getrandom(sent.nonce, sizeof(sent.nonce), 0) != sizeof(sent.nonce))
        return 73;
    auto transmit = [&] {
        return send(d::slot, &sent, sizeof(sent), MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(sent);
    };
    if (code == 61) sent.operation = d::checkSecond;
    if (code == 62) sent.status.policyload ^= 1;
    if (code == 64) {
        d::Reply first{};
        constexpr auto apex = "system_u:system_r:uke_android_apexd_t:s0";
        constexpr auto manager = "system_u:system_r:uke_android_servicemanager_t:s0";
        if (!transmit() || !d::receive(d::slot, first, 5000) ||
            !d::matches(sent, first, apex, manager) || d::matches(sent, first, manager, apex)) return 74;
        first.request.nonce[0] ^= 1;
        if (d::matches(sent, first, apex, manager)) return 76;
        first.request = sent;
        first.avSequence = 0;
        if (d::matches(sent, first, apex, manager)) return 77;
        sent.operation = d::checkSecond;
    }
    pollfd wait{d::slot, POLLIN, 0};
    char byte{};
    if (!transmit() || poll(&wait, 1, 5000) != 1 || recv(d::slot, &byte, 1, MSG_DONTWAIT) != 0)
        return 75;
    return code;
}

int main(int argc, char** argv) {
    if (getpid() != 1 || getppid() || getuid() || getgid() ||
        prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return 41;
    if (!label(nullptr, "system_u:system_r:uke_android_init_t:s0")) return 42;
    if (!label("/system/bin/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0")) return 43;
    if (!label("/system/bin/servicemanager",
               "system_u:object_r:uke_android_servicemanager_exec_t:s0")) return 44;
    if (argc == 2 && !strcmp(argv[1], "order")) return invalidRequest(61);
    if (argc == 2 && !strcmp(argv[1], "stale")) return invalidRequest(62);
    if (argc == 2 && !strcmp(argv[1], "disconnect")) return invalidRequest(63);
    if (argc == 2 && !strcmp(argv[1], "repeated")) return invalidRequest(64);
    if (argc == 2 && !strcmp(argv[1], "live")) {
        const int fd = uke::session::hosted::decision::slot;
        if (!uke::session::hosted::decision::peer(fd)) return 55;
        if (!uke::session::hosted::Policy::ready()) return 56;
        execl("/bionic", "/bionic", "resume", nullptr);
        return 57;
    }
    if (argc == 2 && !strcmp(argv[1], "resume")) {
        using Policy = uke::session::hosted::Policy;
        if (Policy::hosted() || !Policy::resume()) return 58;
        if (fcntl(uke::session::hosted::decision::slot, F_GETFD) != -1 || errno != EBADF) return 59;
        const char* a = Policy::serviceContext("/system/bin/apexd");
        const char* s = Policy::serviceContext("/system/bin/servicemanager");
        if (!a || strcmp(a, "system_u:system_r:uke_android_apexd_t:s0") ||
            !s || strcmp(s, "system_u:system_r:uke_android_servicemanager_t:s0") ||
            Policy::serviceContext("/system/bin/init") || Policy::serviceContext("/svc/apexd"))
            return 60;
        return 54;
    }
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
