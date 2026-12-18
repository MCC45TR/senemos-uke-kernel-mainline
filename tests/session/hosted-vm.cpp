// SPDX-License-Identifier: MIT
// Diskless ARM64 QEMU initramfs only. Never package this as a guest service.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/sched.h>
#include <sched.h>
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
#include "../../boot/session/policy-view.hpp"
#include "../../boot/session/binder.hpp"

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

static bool mapChild(pid_t pid, const char* name) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
    constexpr char value[] = "0 1000 1\n1 100000 65535\n";
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = write(fd, value, strlen(value)) == ssize_t(strlen(value));
    close(fd);
    return ok;
}

static bool run(const char* path, int expected) {
    bool bionic = !strcmp(path, "/bionic");
    const bool live = bionic && (expected == 54 || expected >= 61);
    uke::session::hosted::PolicyChannel channel;
    if (live && !channel.begin()) {
        dprintf(2, "policy channel failed errno=%d\n", errno);
        return false;
    }
    int gate[2]{};
    clone_args args{};
    args.flags = CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID;
    args.exit_signal = SIGCHLD;
    if (bionic && pipe2(gate, O_CLOEXEC)) return false;
    pid_t pid = bionic ? syscall(SYS_clone3, &args, sizeof(args)) : fork();
    if (!pid) {
        if (bionic) {
            close(gate[1]);
            char start{};
            if (read(gate[0], &start, 1) != 1 || start != 'G' || getpid() != 1 ||
                setgroups(0, nullptr) || setresgid(0, 0, 0) || setresuid(0, 0, 0)) {
                dprintf(2, "login namespace failed errno=%d\n", errno);
                _exit(20);
            }
            if (mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) ||
                !uke::session::hosted::mountPolicyView("/sys")) {
                dprintf(2, "policy view failed errno=%d\n", errno);
                _exit(18);
            }
            if (!access("/system/lib64/libbinder.so", F_OK) &&
                mount("proc", "/proc", "proc", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC,
                      "hidepid=2")) _exit(25);
            if (expected == 52 && umount2("/sys/fs/selinux/mls", MNT_DETACH)) _exit(23);
            if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(9);
            if (live && !channel.exportToChild()) _exit(24);
            const char* mode = expected == 54 ? "live" : expected == 52 ? "incomplete" :
                               expected == 50 ? "gate" : expected == 61 ? "order" :
                               expected == 62 ? "stale" : expected == 63 ? "disconnect" :
                               expected == 64 ? "repeated" : "read";
            execl(path, path, mode, nullptr);
            _exit(19);
        }
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(9);
        execl("/entry", "/entry", path, nullptr);
        _exit(10);
    }
    if (bionic && pid > 0) {
        close(gate[0]);
        if (!mapChild(pid, "uid_map") || !mapChild(pid, "gid_map") || write(gate[1], "G", 1) != 1)
            dprintf(2, "map child failed errno=%d\n", errno);
        close(gate[1]);
    }
    int status{};
    if (pid < 0 || waitpid(pid, &status, 0) != pid) return false;
    if (!WIFEXITED(status)) {
        dprintf(2, "exec %s unexpected wait status=%d\n", path, status);
        return false;
    }
    dprintf(2, "exec %s exit=%d expected=%d\n", path, WEXITSTATUS(status), expected);
    return WEXITSTATUS(status) == expected && (!live || channel.finish() == (expected == 54));
}

static bool test() {
    if (mount("proc", "/proc", "proc", 0, nullptr) ||
        mount("sysfs", "/sys", "sysfs", MS_RDONLY, nullptr) ||
        !matches("/proc/device-tree/compatible", "linux,dummy-virt") ||
        mount("selinuxfs", "/sys/fs/selinux", "selinuxfs", 0, nullptr) ||
        !matches("/sys/fs/selinux/enforce", "1"))
        return false;
    const bool services = !access("/system/lib64/libbinder.so", F_OK);
    if (services) {
        if (mount("tmpfs", "/private", "tmpfs", MS_NOSUID | MS_NOEXEC, "size=1m")) return false;
        uke::session::setup_binder("/private");
        if (symlink("/private/binderfs/binder", "/dev/binder")) return false;
    }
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
    if (!access("/bionic", F_OK)) {
        if (!label("/bionic", "system_u:object_r:uke_probe_exec_t:s0") ||
            !label("/system/bin/apexd", "system_u:object_r:uke_android_apexd_exec_t:s0") ||
            !label("/system/bin/servicemanager", "system_u:object_r:uke_android_servicemanager_exec_t:s0"))
            return false;
        constexpr auto library = "system_u:object_r:uke_probe_lib_t:s0";
        if (!label("/system/bin/bootstrap/linker64", library)) return false;
        DIR* libs = opendir("/system/lib64");
        if (!libs) return false;
        while (auto* item = readdir(libs)) {
            if (item->d_name[0] == '.') continue;
            auto path = std::string("/system/lib64/") + item->d_name;
            if (item->d_type != DT_REG || !label(path.c_str(), library)) return false;
        }
        closedir(libs);
        if (services && (!label("/dev/kmsg", "system_u:object_r:uke_probe_log_t:s0") ||
                         !label("/system/etc/selinux/plat_service_contexts", library))) return false;
        if (mount("/system", "/system", nullptr, MS_BIND, nullptr) ||
            mount(nullptr, "/system", nullptr, MS_REMOUNT | MS_BIND | MS_NOSUID | MS_NODEV | MS_RDONLY,
                  nullptr)) return false;
        for (int code : {54, 40, 50, 52, 61, 62, 63, 64})
            if (!run("/bionic", code)) return false;
        dprintf(2, "PASS refused out-of-order, stale, disconnected and repeated policy requests\n");
        dprintf(2, "PASS mapped Bionic PID 1 received live create and access decisions\n");
        dprintf(2, "PASS mapped PID 1 refuses incomplete policy view\n");
        dprintf(2, "PASS hosted gate still requires live create and access decisions\n");
        dprintf(2, "PASS PenguinOS Bionic reads enforcing view, classes and service labels\n");
    }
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
