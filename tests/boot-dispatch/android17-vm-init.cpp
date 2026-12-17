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

#ifdef UKE_VM_PACKED_ANDROID
// Compile the actual private loader into this test translation unit. Keep
// the guest route out of the product binary and its command line.
#define main unused_dispatcher_entry
#include "../../boot/initramfs/uke-boot-dispatch.cpp"
#undef main

// Only after verifying the signed, disposable UFS fixture. The listener
// uses O_APPEND for both operations. Bound the hold time even on failure.
static void test_guest_wakeup()
{
    constexpr auto flags = MS_NOSUID | MS_NODEV | MS_NOEXEC;
    require(umount("/sys") == 0 && mount("sysfs", "/sys", "sysfs", flags, nullptr) == 0,
            "mount isolated guest sysfs");
    constexpr auto active = "/sys/power/wake_lock";
    constexpr auto idle = "/sys/power/wake_unlock";
    const auto expect = [](const char* path, std::string_view expected) {
        const File file{open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
        char data[128];
        require(file.fd >= 0, "open guest wakeup list");
        const auto size = read(file.fd, data, sizeof data);
        require(size >= 0, "read guest wakeup list");
        if (std::string_view(data, size_t(size)) != expected)
            throw std::runtime_error("unexpected guest wakeup state");
    };
    const auto send = [](const char* path, std::string_view value) {
        const File file{open(path, O_WRONLY | O_APPEND | O_NOFOLLOW | O_CLOEXEC)};
        require(file.fd >= 0 && write(file.fd, value.data(), value.size()) == ssize_t(value.size()),
                "update guest wakeup source");
    };
    expect(active, "\n");
    expect(idle, "\n");
    send(active, "uke_vm 5000000000");
    expect(active, "uke_vm\n");
    expect(idle, "\n");
    send(idle, "uke_vm");
    expect(active, "\n");
    expect(idle, "uke_vm\n");
    require(umount("/sys") == 0 && mount("sysfs", "/sys", "sysfs", flags | MS_RDONLY, nullptr) == 0,
            "restore read-only guest sysfs");
    std::fprintf(stderr, "vm-init: acquired and released the guest wakeup source\n");
}

// Only the disposable UFS guest uses this trace. Select the daemon
// before enabling any events. No payload buffers or ioctl data.
static void trace_guest_listener()
{
    const char* root = "/sys/kernel/tracing";
    require(mount("tracefs", root, "tracefs", MS_NOSUID | MS_NOEXEC | MS_NODEV, nullptr) == 0,
            "mount guest tracefs");
    for (const auto* event : {"sys_enter_openat", "sys_exit_openat", "sys_enter_setuid", "sys_exit_setuid",
                              "sys_enter_getdents64", "sys_exit_getdents64", "sys_exit_epoll_create1"}) {
        const auto path = std::string(root) + "/events/syscalls/" + event;
        const auto set = [&path](const char* name, std::string_view value) {
            const File file{open((path + name).c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW)};
            require(file.fd >= 0 && write(file.fd, value.data(), value.size()) == ssize_t(value.size()),
                    "configure guest listener event");
        };
        // Observe only event loop creation for the seeder. No entropy or
        // socket traffic is traced.
        set("/filter", std::string_view(event) == "sys_exit_epoll_create1"
                           ? "COMM == \"prng_seeder\"\n" : "COMM == \"qseecomd\"\n");
        set("/enable", "1\n");
    }
    require(umount(root) == 0, "unmount guest tracefs");
}

static bool matches(const char* path, const char* expected);

static void load_guest_ramdisk(std::string_view release)
{
    const auto slot = android_slot(read_boot_parameter_file("/proc/cmdline"),
                                   read_boot_parameter_file("/proc/bootconfig"));
    const auto label = "PARTNAME=vbmeta_system" + slot + "\n";
    if (!matches("/sys/class/block/sda4/uevent", label.c_str()))
        throw std::runtime_error("guest vbmeta_system slot mismatch");
    const auto text = read_manifest("/handoff/manifest", true);
    const auto manifest = systemd_manifest(text);
    if (manifest.release != release)
        throw std::runtime_error("guest kernel release mismatch");
    const File child{open("/dev/sda4", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    require(child.fd >= 0, "open guest vbmeta_system");
    verify_vbmeta(child.fd, manifest);
    std::fprintf(stderr, "vm-init: verified UFS vbmeta_system%s\n", slot.c_str());
    const auto archive = uke::boot::load_payload("/handoff/first-stage.cpio.gz", manifest.payload);
    stage_android_root(systemd_android_entries(archive), "/sysroot.android");
}
#endif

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
    const bool packed = matches("/proc/bootconfig", "uke.vm_guard = \"isolated-ufs\"");
    if (packed) {
        if (!test_partition_guards()) {
            std::fprintf(stderr, "vm-init: UFS protection failed, refusing Android\n");
            return 2;
        }
        std::fprintf(stderr, "vm-init: Fedora and persist writes refused, userdata and LU writable\n");
#ifdef UKE_VM_PACKED_ANDROID
        try {
            load_guest_ramdisk(os.release);
            if (matches("/proc/bootconfig", "uke.vm_listener = \"isolated-ssd\"")) {
                if (!matches("/sys/class/block/sda13/uevent", "PARTNAME=ssd\n") ||
                    !matches("/sys/class/block/sda13/size", "64\n"))
                    throw std::runtime_error("missing synthetic SSD extent");
                if (!matches("/sys/class/misc/hw_random/rng_current", "virtio_rng.0\n"))
                    throw std::runtime_error("missing virtual hardware RNG");
                std::fprintf(stderr, "vm-init: VirtIO hardware RNG selected\n");
                test_guest_wakeup();
                trace_guest_listener();
                std::fprintf(stderr, "vm-init: observing guest listener opens\n");
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "vm-init: archive refused: %s\n", error.what());
            return 2;
        }
#else
        std::fprintf(stderr, "vm-init: rebuild with the packed Android loader\n");
        return 2;
#endif
    }
    if (klogctl(8, nullptr, 8) || umount("/proc") || umount("/sys")) {
        std::perror("vm-init: prepare");
        return 2;
    }
    if (packed) {
        if (umount2("/dev", MNT_DETACH) || chdir("/sysroot.android") ||
            mount(".", "/", nullptr, MS_MOVE, nullptr) || chroot(".") || chdir("/")) {
            std::perror("vm-init: switch to Android tmpfs");
            return 2;
        }
        std::fprintf(stderr, "vm-init: switched to verified Android archive on tmpfs\n");
    }
    std::fprintf(stderr, "vm-init: kernel %s, executing /init as PID 1\n", os.release);
    char init[] = "/init";
    char* args[] = {init, nullptr};
    char* env[] = {nullptr};
    execve(init, args, env);
    std::perror("vm-init: execve");
    return 1;
}
