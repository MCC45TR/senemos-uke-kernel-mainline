// SPDX-License-Identifier: MIT
// Isolated QEMU test entry for Senemos' fixed rdinit. Never ship this ELF.
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <unistd.h>

static bool matches(const char* path, const char* expected)
{
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    char data[4096]{};
    const auto n = read(fd, data, sizeof data - 1);
    close(fd);
    return n > 0 && std::strstr(data, expected);
}

int main()
{
    if (getpid() != 1 || geteuid() != 0) return 2;
    const auto flags = MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY;
    if (mount("sysfs", "/sys", "sysfs", flags, nullptr) ||
        mount("proc", "/proc", "proc", flags, nullptr)) {
        std::perror("vm-init: mount");
        return 2;
    }
    struct utsname os {};
    if (uname(&os) || !matches("/sys/firmware/devicetree/base/compatible", "linux,dummy-virt") ||
        !matches("/proc/bootconfig", "uke.vm_test = \"isolated-android17\"")) {
        std::fprintf(stderr, "vm-init: unexpected guest, refusing Android\n");
        return 2;
    }
    char disk[256]{};
    if (readlink("/sys/class/block/vda", disk, sizeof disk - 1) > 0)
        std::fprintf(stderr, "vm-init: virtual disk %s\n", disk);
    if (klogctl(8, nullptr, 8) || umount("/proc") || umount("/sys")) {
        std::perror("vm-init: prepare");
        return 2;
    }
    std::fprintf(stderr, "vm-init: kernel %s, executing /init as PID 1\n", os.release);
    char init[] = "/init";
    char* args[] = {init, nullptr};
    char* env[] = {nullptr};
    execve(init, args, env);
    std::perror("vm-init: execve");
    return 1;
}
