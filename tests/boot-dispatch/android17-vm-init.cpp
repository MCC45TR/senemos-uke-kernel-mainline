// SPDX-License-Identifier: MIT
// Isolated QEMU test entry for Senemos' fixed rdinit. Never ship this ELF.
#include "../../boot/initramfs/partition-readonly.h"
#include <cerrno>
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

// QEMU only. Verify the flag survives closing the selector's descriptor.
// Use the same bytes for the rejected write even on a broken guest kernel.
static bool protect_fixture(const char* path, const char* state)
{
    if (!matches(state, "0\n")) return false;
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_EXCL | O_CLOEXEC);
    if (fd < 0) return false;
    const bool locked = uke::boot::set_partition_readonly(fd);
    close(fd);
    if (!locked || !matches(state, "1\n")) return false;
    const int probe = open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (probe < 0) return errno == EROFS || errno == EACCES;
    char bytes[4096];
    const bool refused = pread(probe, bytes, sizeof bytes, 0) == sizeof bytes &&
        pwrite(probe, bytes, sizeof bytes, 0) == -1 && (errno == EPERM || errno == EROFS);
    close(probe);
    return refused;
}

static bool test_partition_guards()
{
    for (int n = 0; n < 100 && access("/dev/sda7", F_OK) != 0; ++n)
        usleep(50000);
    return matches("/sys/class/block/sda6/uevent", "PARTNAME=fedora_fixture\n") &&
        matches("/sys/class/block/sda7/uevent", "PARTNAME=persist\n") &&
        matches("/sys/class/block/sda5/uevent", "PARTNAME=userdata\n") &&
        protect_fixture("/dev/sda6", "/sys/class/block/sda6/ro") &&
        protect_fixture("/dev/sda7", "/sys/class/block/sda7/ro") &&
        matches("/sys/class/block/sda5/ro", "0\n") &&
        matches("/sys/class/block/sda/ro", "0\n");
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
    if (matches("/proc/bootconfig", "uke.vm_guard = \"isolated-ufs\"")) {
        if (!test_partition_guards()) {
            std::fprintf(stderr, "vm-init: UFS protection failed, refusing Android\n");
            return 2;
        }
        std::fprintf(stderr, "vm-init: Fedora and persist writes refused, userdata and LU writable\n");
    }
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
