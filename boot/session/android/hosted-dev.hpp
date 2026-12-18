// SPDX-License-Identifier: MIT
#pragma once

#include <fcntl.h>
#include <linux/magic.h>
#include <sys/mount.h>
#include <linux/mount.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace uke::session::hosted {

// Private exec contract between the namespace launcher and hosted init.
// The mount FDs cover individual inodes, never a host directory.
inline constexpr int first = 48, count = 4;
inline constexpr const char* names[count] = {"zygote", "ready", "request", "windows"};
inline constexpr mode_t modes[count] = {
    S_IFSOCK | 0600, S_IFSOCK | 0622, S_IFREG | 0644, S_IFSOCK | 0622
};

inline bool identity(int fd, int index, struct stat& st, uid_t uid, gid_t gid) {
    return index >= 0 && index < count && !fstat(fd, &st) &&
           st.st_mode == modes[index] && st.st_nlink == 1 &&
           st.st_uid == uid && st.st_gid == gid && (!S_ISREG(st.st_mode) || st.st_size == 0);
}

inline bool restricted(int fd) {
    constexpr auto required = ST_RDONLY | ST_NOSUID | ST_NODEV | ST_NOEXEC;
    struct statvfs fs{};
    return !fstatvfs(fd, &fs) && (fs.f_flag & required) == required;
}

inline bool sessionInit() {
    return getpid() == 1 && !getuid() && !geteuid() && !getgid() && !getegid();
}

// Called immediately after the hosted first stage creates its final /dev.
// Failure is terminal for the private namespace, before any services run.
inline bool attachBootFiles() {
    if (!sessionInit()) return false;
    struct statfs fs{};
    struct stat dev{}, sources[count]{};
    if (statfs("/dev", &fs) || fs.f_type != TMPFS_MAGIC || lstat("/dev", &dev) ||
            !S_ISDIR(dev.st_mode) || dev.st_uid || dev.st_gid || (dev.st_mode & 0022)) return false;
    for (int i = 0; i < count; ++i) {
        if (!identity(first + i, i, sources[i], 0, 0) || !restricted(first + i)) return false;
        for (int j = 0; j < i; ++j)
            if (sources[i].st_dev == sources[j].st_dev &&
                    sources[i].st_ino == sources[j].st_ino) return false;
    }
    constexpr auto base = "/dev/uke-host";
    if (mkdir(base, 0700)) return false;
    const int dir = open(base, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dir < 0) return false;
    bool valid = true;
    for (int i = 0; i < count && valid; ++i) {
        const int target = openat(dir, names[i], O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC |
                                  O_WRONLY, 0600);
        if (target < 0 || close(target) ||
                syscall(__NR_move_mount, first + i, "", dir, names[i], MOVE_MOUNT_F_EMPTY_PATH)) {
            valid = false;
            break;
        }
        const int mounted = openat(dir, names[i], O_PATH | O_NOFOLLOW | O_CLOEXEC);
        struct stat check{};
        valid = mounted >= 0 && identity(mounted, i, check, 0, 0) && restricted(mounted) &&
                check.st_dev == sources[i].st_dev && check.st_ino == sources[i].st_ino;
        if (mounted >= 0) close(mounted);
    }
    for (int i = 0; i < count; ++i) close(first + i);
    // Android AID_SYSTEM may traverse after the whole group is in place.
    valid = valid && !fchown(dir, 0, 1000) && !fchmod(dir, 0750);
    close(dir);
    return valid;
}
} // namespace uke::session::hosted
