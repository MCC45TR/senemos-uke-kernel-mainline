// SPDX-License-Identifier: MIT
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <initializer_list>
#include <linux/android/binder.h>
#include <linux/magic.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace uke::session::hosted {

// Only the broker may construct this view. Never populate the physical
// device tree, open a block device or load modules in a desktop session.
struct FirstStage {
    static bool filesystem(const char* path, unsigned long type, unsigned long required) {
        struct stat dir{};
        struct statfs fs{};
        struct statvfs info{};
        return !lstat(path, &dir) && S_ISDIR(dir.st_mode) && !statfs(path, &fs) &&
               static_cast<unsigned long>(fs.f_type) == type && !statvfs(path, &info) &&
               (info.f_flag & required) == required;
    }

    static bool mapped(const char* path) {
        FILE* f = fopen(path, "re");
        if (!f) return false;
        unsigned inside, outside, size;
        bool ok = fscanf(f, "%u%u%u", &inside, &outside, &size) == 3 && !inside &&
                  outside && outside != 65534 && outside != ~0u && size == 1;
        fclose(f);
        return ok;
    }

    static bool binder() {
        struct stat fs{};
        if (!filesystem("/dev/binderfs", BINDERFS_SUPER_MAGIC, ST_NOSUID | ST_NOEXEC) ||
                lstat("/dev/binderfs", &fs)) return false;
        dev_t ids[3]{};
        size_t used = 0;
        for (const char* name : {"binder", "hwbinder", "vndbinder"}) {
            char link[32], node[48];
            snprintf(link, sizeof(link), "/dev/%s", name);
            snprintf(node, sizeof(node), "/dev/binderfs/%s", name);
            struct stat target{}, actual{};
            if (lstat(node, &target) || !S_ISCHR(target.st_mode) || target.st_dev != fs.st_dev ||
                    stat(link, &actual) || actual.st_ino != target.st_ino ||
                    actual.st_dev != target.st_dev) return false;
            for (size_t i = 0; i < used; ++i)
                if (ids[i] == target.st_rdev) return false;
            ids[used++] = target.st_rdev;
            const int fd = open(node, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) return false;
            binder_version version{};
            bool ok = !ioctl(fd, BINDER_VERSION, &version) &&
                      version.protocol_version == BINDER_CURRENT_PROTOCOL_VERSION;
            close(fd);
            if (!ok) return false;
        }
        return true;
    }

    static bool cleanDev() {
        constexpr const char* allowed[] = {
            ".", "..", "binder", "hwbinder", "vndbinder", "binderfs",
            "null", "zero", "random", "urandom"
        };
        DIR* dir = opendir("/dev");
        if (!dir) return false;
        size_t count = 0;
        errno = 0;
        while (auto* item = readdir(dir)) {
            bool known = false;
            for (const auto* name : allowed)
                if (!strcmp(item->d_name, name)) known = true;
            if (!known) {
                closedir(dir);
                return false;
            }
            ++count;
        }
        const bool ok = !errno && count == sizeof(allowed) / sizeof(*allowed);
        closedir(dir);
        if (!ok) return false;
        struct Node { const char* path; unsigned minorId; };
        for (auto node : {Node{"/dev/null", 3}, Node{"/dev/zero", 5},
                          Node{"/dev/random", 8}, Node{"/dev/urandom", 9}}) {
            struct stat st{};
            if (lstat(node.path, &st) || !S_ISCHR(st.st_mode) ||
                    st.st_rdev != makedev(1, node.minorId)) return false;
        }
        return binder();
    }

    static bool isolated() {
        constexpr auto flags = ST_NOSUID | ST_NODEV | ST_NOEXEC;
        if (getpid() != 1 || getppid() || getuid() || geteuid() || getgid() || getegid() ||
                prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1 ||
                !filesystem("/proc", PROC_SUPER_MAGIC, flags | ST_RDONLY) ||
                !mapped("/proc/self/uid_map") || !mapped("/proc/self/gid_map") ||
                !filesystem("/dev", TMPFS_MAGIC, flags) ||
                !filesystem("/mnt", TMPFS_MAGIC, flags)) return false;
        for (const char* path : {"/proc/sys", "/proc/cmdline", "/proc/bootconfig",
                                 "/sys/block", "/sys/devices", "/dev/block", "/dev/mapper",
                                 "/dev/loop-control", "/dev/kmsg"}) {
            struct stat st{};
            if (!lstat(path, &st) || errno != ENOENT) return false;
        }
        return true;
    }

    // Binder observer sampling must be stable within this guest. Keep the
    // host boot ID hidden and pin the fresh UUID before any service exec.
    static constexpr const char* bootIdPath = "/dev/uke-boot-id";
    static bool publishBootId() {
        unsigned char random[16];
        ssize_t n;
        do {
            n = getrandom(random, sizeof(random), 0);
        } while (n < 0 && errno == EINTR);
        if (n != sizeof(random)) return false;
        random[6] = (random[6] & 0x0f) | 0x40;
        random[8] = (random[8] & 0x3f) | 0x80;
        constexpr char hex[] = "0123456789abcdef";
        char id[37];
        size_t pos = 0;
        for (size_t i = 0; i < sizeof(random); ++i) {
            if (i == 4 || i == 6 || i == 8 || i == 10) id[pos++] = '-';
            id[pos++] = hex[random[i] >> 4];
            id[pos++] = hex[random[i] & 15];
        }
        id[pos++] = '\n';
        int fd = open(bootIdPath, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) return false;
        const bool written = pos == sizeof(id) && write(fd, id, sizeof(id)) == sizeof(id) &&
                             !fchmod(fd, 0444);
        constexpr auto flags = MS_RDONLY | MS_NOSUID | MS_NOEXEC | MS_NODEV;
        return !close(fd) && written && !mount(bootIdPath, bootIdPath, nullptr, MS_BIND, nullptr) &&
               !mount(nullptr, bootIdPath, nullptr, MS_BIND | MS_REMOUNT | flags, nullptr);
    }

    static bool prepare() {
        return isolated() && cleanDev() && publishBootId() &&
               !mkdir("/dev/socket", 0755) && !mkdir("/dev/pts", 0755) &&
               !mount("devpts", "/dev/pts", "devpts", MS_NOSUID | MS_NOEXEC,
                      "newinstance,ptmxmode=0666,mode=0600") &&
               !symlink("pts/ptmx", "/dev/ptmx");
    }
};
} // namespace uke::session::hosted
