// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include <linux/magic.h>
#include <linux/mount.h>
#include <linux/openat2.h>
#include <string>
#include <sys/mount.h>
#include <sys/statfs.h>
#include <sys/syscall.h>

namespace uke::session::hosted {
// Run only inside the private bootstrap namespace. Discard it on error.
// Never attach the selinuxfs root or a transaction file to the guest.
inline bool mountPolicyView(const std::string& target) {
    struct Source {
        const char* name;
        bool directory;
        frames::Fd mount;
        explicit Source(const char* name, bool directory = false)
            : name(name), directory(directory) {}
    };
    Source sources[]{Source("enforce"), Source("status"), Source("class", true),
                     Source("deny_unknown"), Source("mls")};
    frames::Fd root(open("/sys/fs/selinux", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct statfs fs{};
    struct stat st{};
    if (root.value < 0 || fstatfs(root.value, &fs) || fs.f_type != SELINUX_MAGIC ||
        lstat(target.c_str(), &st) || !S_ISDIR(st.st_mode)) return false;
    for (auto& source : sources) {
        open_how how{};
        how.flags = O_PATH | O_CLOEXEC;
        how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
        frames::Fd node(syscall(SYS_openat2, root.value, source.name, &how, sizeof(how)));
        if (node.value < 0 || fstat(node.value, &st) ||
            !(source.directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode))) return false;
        source.mount.reset(open_tree(node.value, "", AT_EMPTY_PATH | OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC));
        mount_attr attrs{};
        attrs.attr_set = MOUNT_ATTR_RDONLY | MOUNT_ATTR_NODEV | MOUNT_ATTR_NOEXEC | MOUNT_ATTR_NOSUID;
        if (source.mount.value < 0 || mount_setattr(source.mount.value, "", AT_EMPTY_PATH,
                                                   &attrs, sizeof(attrs))) return false;
    }
    constexpr auto flags = MS_NOSUID | MS_NOEXEC | MS_NODEV;
    if (mount("tmpfs", target.c_str(), "tmpfs", flags, "size=128k,mode=0755") ||
        mkdir((target + "/fs").c_str(), 0755)) return false;
    const auto base = target + "/fs/selinux";
    if (mkdir(base.c_str(), 0755)) return false;
    for (const auto& source : sources) {
        const auto path = base + "/" + source.name;
        if (source.directory) {
            if (mkdir(path.c_str(), 0555)) return false;
        } else {
            frames::Fd file(open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0400));
            if (file.value < 0) return false;
        }
        if (move_mount(source.mount.value, "", AT_FDCWD, path.c_str(), MOVE_MOUNT_F_EMPTY_PATH))
            return false;
    }
    return !mount(nullptr, target.c_str(), nullptr, MS_BIND | MS_REMOUNT | MS_RDONLY | flags, nullptr);
}
} // namespace uke::session::hosted
