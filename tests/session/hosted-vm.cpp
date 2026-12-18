// SPDX-License-Identifier: MIT
// Diskless ARM64 QEMU initramfs only. Never package this as a guest service.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "../../boot/session/policy-query.hpp"
#include "../../boot/session/policy-launch.hpp"

static bool matches(const char* path, const char* expected) {
    char buffer[256]{};
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    return n > 0 && !strcmp(buffer, expected);
}

static int child(const char* path, const char* arg) {
    if (prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return 11;
    if (!strcmp(path, "/entry")) {
        if (!matches("/proc/self/attr/current", "system_u:system_r:uke_android_init_t:s0")) return 12;
        if (uke::session::hosted::PolicyQuery::ready() ||
            open("/sys/fs/selinux/access", O_RDWR | O_CLOEXEC) >= 0) return 17;
        execl(arg, arg, nullptr);
        return errno == EACCES ? 13 : 14;
    }
    if (!strcmp(path, "/svc/apexd") &&
        matches("/proc/self/attr/current", "system_u:system_r:uke_android_apexd_t:s0")) return 21;
    if (!strcmp(path, "/svc/servicemanager") &&
        matches("/proc/self/attr/current", "system_u:system_r:uke_android_servicemanager_t:s0")) return 22;
    return 15;
}

static bool run(const char* path, int expected) {
    pid_t pid = fork();
    if (!pid) {
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(9);
        execl("/entry", "/entry", path, nullptr);
        _exit(10);
    }
    int status{};
    if (pid < 0 || waitpid(pid, &status, 0) != pid) return false;
    if (!WIFEXITED(status)) {
        dprintf(2, "exec %s unexpected wait status=%d\n", path, status);
        return false;
    }
    dprintf(2, "exec %s exit=%d expected=%d\n", path, WEXITSTATUS(status), expected);
    return WEXITSTATUS(status) == expected;
}

static bool test() {
    if (mount("proc", "/proc", "proc", 0, nullptr) ||
        mount("sysfs", "/sys", "sysfs", MS_RDONLY, nullptr) ||
        !matches("/proc/device-tree/compatible", "linux,dummy-virt") ||
        mount("selinuxfs", "/sys/fs/selinux", "selinuxfs", 0, nullptr) ||
        !matches("/sys/fs/selinux/enforce", "1"))
        return false;
    int file = open("/policy", O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (file < 0 || fstat(file, &st) || st.st_size <= 0) return false;
    void* data = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, file, 0);
    int load = open("/sys/fs/selinux/load", O_WRONLY | O_CLOEXEC);
    if (data == MAP_FAILED || load < 0 || write(load, data, st.st_size) != st.st_size) return false;
    close(load);
    close(file);
    munmap(data, st.st_size);
    auto label = [](const char* path, const char* ctx) {
        return !setxattr(path, "security.selinux", ctx, strlen(ctx) + 1, 0);
    };
    if (uke::session::hosted::policyPreflight() ||
        !label("/usr/libexec/uke-android-policy-query", "system_u:object_r:uke_android_query_exec_t:s0") ||
        !label("/entry", "system_u:object_r:uke_probe_exec_t:s0") ||
        !label("/svc/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0") ||
        !label("/svc/servicemanager", "system_u:object_r:uke_android_servicemanager_exec_t:s0") ||
        mount("/svc", "/svc", nullptr, MS_BIND, nullptr) ||
        mount(nullptr, "/svc", nullptr, MS_REMOUNT | MS_BIND | MS_NOSUID | MS_RDONLY, nullptr))
        return false;
    struct statvfs fs{};
    if (statvfs("/svc", &fs) || !(fs.f_flag & ST_NOSUID) || !(fs.f_flag & ST_RDONLY)) return false;
    if (!uke::session::hosted::policyPreflight()) {
        dprintf(2, "REFUSED hosted kernel policy before service exec\n");
        return false;
    }
    dprintf(2, "PASS confined query helper and refused unlabelled helper\n");
    return run("/svc/apexd", 21) && run("/svc/servicemanager", 22) &&
           run("/svc/unlabelled", 13) && matches("/sys/fs/selinux/enforce", "1");
}

int main(int argc, char** argv) {
    if (getpid() != 1) return child(argv[0], argc == 2 ? argv[1] : "");
    bool ok = test();
    dprintf(2, "%s hosted enforcing transitions with NNP and nosuid (errno=%d)\n",
            ok ? "PASS" : "FAIL", ok ? 0 : errno);
    reboot(RB_POWER_OFF);
    return ok ? 0 : 1;
}
