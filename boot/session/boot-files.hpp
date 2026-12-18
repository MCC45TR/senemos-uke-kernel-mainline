// SPDX-License-Identifier: MIT
#pragma once

#include "android/hosted-dev.hpp"
#include "android/uke-policy-channel.hpp"
#include "frames.hpp"

namespace uke::session::hosted {

// Pin the selected ROM's source inodes before creating namespaces.
// The parent owns all copies. Export only to the bootstrap child.
class BootFiles final {
    frames::Fd files[count];
public:
    bool pin(const char* directory) {
        if (files[0].value >= 0 || !directory || directory[0] != '/' ||
                !getuid() || getuid() != geteuid() || getgid() != getegid()) return false;
        frames::Fd dir(open(directory, O_PATH | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC));
        struct stat st{};
        if (dir.value < 0 || fstat(dir.value, &st) || st.st_uid != getuid() ||
                st.st_gid != getgid() || (st.st_mode & 07777) != 0700) return false;
        for (int i = 0; i < count; ++i) {
            frames::Fd file(openat(dir.value, names[i], O_PATH | O_NOFOLLOW | O_CLOEXEC));
            if (file.value < 0 || !identity(file.value, i, st, getuid(), getgid())) return false;
            files[i].reset(fcntl(file.value, F_DUPFD_CLOEXEC, decision::slot + 1));
            if (files[i].value < 0) return false;
        }
        return true;
    }
    bool exportToChild() const {
        for (int i = 0; i < count; ++i) {
            if (files[i].value < 0 || fcntl(first + i, F_GETFD) != -1 || errno != EBADF)
                return false;
        }
        for (int i = 0; i < count; ++i)
            if (dup2(files[i].value, first + i) < 0) return false;
        return true;
    }
};

// Run as the isolated PID 1 before detaching the old root. open_tree
// requires a source in the current mount namespace. Reopen locally and
// compare to the inherited inode before cloning from that exact handle.
inline bool prepareBootFiles(const char* directory) {
    if (!sessionInit() || !directory || directory[0] != '/') return false;
    frames::Fd dir(open(directory, O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (dir.value < 0) return false;
    frames::Fd detached[count];
    for (int i = 0; i < count; ++i) {
        frames::Fd local(openat(dir.value, names[i], O_PATH | O_NOFOLLOW | O_CLOEXEC));
        struct stat pin{}, actual{};
        if (local.value < 0 || !identity(first + i, i, pin, 0, 0) ||
                !identity(local.value, i, actual, 0, 0) ||
                actual.st_dev != pin.st_dev || actual.st_ino != pin.st_ino) return false;
        detached[i].reset(syscall(__NR_open_tree, local.value, "",
                                  OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC | AT_EMPTY_PATH));
        mount_attr attrs{};
        attrs.attr_set = MOUNT_ATTR_RDONLY | MOUNT_ATTR_NOSUID | MOUNT_ATTR_NODEV | MOUNT_ATTR_NOEXEC;
        if (detached[i].value < 0 ||
                syscall(__NR_mount_setattr, detached[i].value, "", AT_EMPTY_PATH,
                        &attrs, sizeof(attrs)) || !restricted(detached[i].value)) return false;
    }
    for (int i = 0; i < count; ++i)
        if (dup2(detached[i].value, first + i) < 0) return false;
    return true;
}
} // namespace uke::session::hosted
