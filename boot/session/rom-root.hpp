// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include "rom-layout.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <linux/dm-ioctl.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <linux/mount.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <system_error>

namespace uke::session::rom {
namespace detail {
inline void checked(bool ok, const char* operation) {
    if (!ok) throw std::system_error(errno, std::generic_category(), operation);
}

inline frames::Fd staging(const std::string& path) {
    if (path.size() < 2 || path.front() != '/' || path.find('\0') != path.npos ||
            std::filesystem::path(path).lexically_normal() != path || !std::filesystem::is_empty(path))
        throw std::invalid_argument("expected empty Android staging directory");
    frames::Fd dir(open(path.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct statx st{};
    constexpr auto mask = STATX_UID | STATX_MODE | STATX_MNT_ID_UNIQUE;
    checked(dir.value >= 0 && !statx(dir.value, "", AT_EMPTY_PATH, mask, &st), "stat Android staging");
    if ((st.stx_mask & mask) != mask || st.stx_uid || (st.stx_mode & 07777) != 0700)
        throw std::invalid_argument("expected private Android staging directory");
    mnt_id_req request{};
    request.size = MNT_ID_REQ_SIZE_VER0;
    request.mnt_id = st.stx_mnt_id;
    request.param = STATMOUNT_MNT_BASIC;
    struct statmount mount{};
    checked(!syscall(SYS_statmount, &request, &mount, sizeof(mount), 0), "check mount propagation");
    if (!(mount.mask & STATMOUNT_MNT_BASIC) || mount.mnt_propagation != MS_PRIVATE)
        throw std::invalid_argument("expected private Android mount propagation");
    return dir;
}

// Feed only pinned read-only files to LOOP_CONFIGURE. Let the last
// consumer release the loop, including on failure and broker exit.
inline frames::Fd loop(int source, uint64_t offset = 0, uint64_t size = 0) {
    frames::Fd control(open("/dev/loop-control", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    checked(control.value >= 0, "open loop control");
    const int index = ioctl(control.value, LOOP_CTL_GET_FREE);
    checked(index >= 0, "allocate Android image loop");
    const auto path = "/dev/loop" + std::to_string(index);
    frames::Fd block(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    checked(block.value >= 0, "open Android image loop");
    loop_config config{};
    config.fd = source;
    config.info.lo_offset = offset;
    config.info.lo_sizelimit = size;
    config.block_size = 4096;
    config.info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
    checked(!ioctl(block.value, LOOP_CONFIGURE, &config), "configure Android image loop");
    loop_info64 status{};
    checked(!ioctl(block.value, LOOP_GET_STATUS64, &status), "check Android image loop");
    if ((status.lo_flags & config.info.lo_flags) != config.info.lo_flags ||
            status.lo_offset != offset || status.lo_sizelimit != size ||
            (status.lo_flags & LO_FLAGS_PARTSCAN))
        throw std::runtime_error("invalid Android loop mode");
    return block;
}

inline frames::Fd readOnlyExt4(int block, dev_t device) {
    struct stat st{};
    const auto path = "/proc/self/fd/" + std::to_string(block);
    frames::Fd context(fsopen("ext4", FSOPEN_CLOEXEC));
    checked(context.value >= 0 &&
            !fsconfig(context.value, FSCONFIG_SET_STRING, "source", path.c_str(), 0) &&
            !fsconfig(context.value, FSCONFIG_SET_FLAG, "ro", nullptr, 0) &&
            !fsconfig(context.value, FSCONFIG_SET_FLAG, "noload", nullptr, 0) &&
            !fsconfig(context.value, FSCONFIG_CMD_CREATE, nullptr, nullptr, 0),
            "open verified Android filesystem");
    frames::Fd tree(fsmount(context.value, FSMOUNT_CLOEXEC,
                          MOUNT_ATTR_RDONLY | MOUNT_ATTR_NOSUID | MOUNT_ATTR_NODEV));
    checked(tree.value >= 0 && !fstat(tree.value, &st), "mount verified Android filesystem");
    if (st.st_dev != device) throw std::runtime_error("wrong mounted Android device");
    return tree;
}

// One fresh read-only mapping per role. Always remove by the device
// returned by CREATE. Never adopt an existing device or reload its table.
class Mapping final {
    int control;
    dev_t device = 0;
    struct Command {
        dm_ioctl header{};
        dm_target_spec target{};
        char params[512]{};

        explicit Command(dev_t dev) {
            header.version[0] = DM_VERSION_MAJOR;
            header.data_size = sizeof(*this);
            header.data_start = offsetof(Command, target);
            header.dev = dev;
        }
    };
public:
    explicit Mapping(int fd) : control(fd) {}
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    ~Mapping() {
        if (device) {
            Command drop(device);
            drop.header.flags = DM_DEFERRED_REMOVE;
            ioctl(control, DM_DEV_REMOVE, &drop);
        }
    }

    frames::Fd mount(int source, const Layout& layout, size_t index) {
        const auto& part = layout.at(index);
        struct stat st{};
        uint64_t bytes = 0;
        int ro = 0;
        checked(!fstat(source, &st), "stat Android image");
        if (device || !S_ISBLK(st.st_mode) || ioctl(source, BLKGETSIZE64, &bytes) ||
                bytes != part.bytes || ioctl(source, BLKROGET, &ro) || !ro)
            throw std::invalid_argument("expected matching read-only Android block device");
        Command create(0);
        snprintf(create.header.name, sizeof(create.header.name), "uke-rom-%d-%s", getpid(), roles.at(index));
        checked(!ioctl(control, DM_DEV_CREATE, &create), "create Android verity device");
        device = create.header.dev;
        Command load(device);
        load.header.target_count = 1;
        load.header.flags = DM_READONLY_FLAG;
        load.target.length = part.blocks * 8;
        strcpy(load.target.target_type, "verity");
        const auto number = std::to_string(major(st.st_rdev)) + ":" + std::to_string(minor(st.st_rdev));
        const auto count = std::to_string(part.blocks);
        const auto params = "1 " + number + " " + number + " 4096 4096 " + count + " " +
                            count + " sha256 " + part.digest + " " + part.salt;
        if (params.size() >= sizeof(load.params)) throw std::length_error("verity table overflow");
        memcpy(load.params, params.c_str(), params.size() + 1);
        load.target.next = sizeof(load.target) + sizeof(load.params);
        checked(!ioctl(control, DM_TABLE_LOAD, &load), "load Android verity table");
        Command resume(device);
        resume.header.flags = DM_READONLY_FLAG;
        checked(!ioctl(control, DM_DEV_SUSPEND, &resume), "activate Android verity device");
        if (!(resume.header.flags & DM_ACTIVE_PRESENT_FLAG) || !(resume.header.flags & DM_READONLY_FLAG))
            throw std::runtime_error("Android verity device unavailable");
        const auto node = "/dev/dm-" + std::to_string(minor(device));
        frames::Fd dm(open(node.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
        checked(dm.value >= 0 && !fstat(dm.value, &st), "open Android verity device");
        if (!S_ISBLK(st.st_mode) || st.st_rdev != device)
            throw std::runtime_error("wrong Android verity device");
        auto tree = readOnlyExt4(dm.value, device);
        Command drop(device);
        drop.header.flags = DM_DEFERRED_REMOVE;
        checked(!ioctl(control, DM_DEV_REMOVE, &drop), "schedule Android verity cleanup");
        device = 0;
        return tree;
    }
};
} // namespace detail

// Trusted broker only, in a private mount namespace. Return a detached
// recursive tree. No device nodes or mapper handles go to Android.
inline frames::Fd assemble(const Layout& layout, const std::array<int, roles.size()>& devices,
                           const std::string& scratch) {
    auto stage = detail::staging(scratch);
    frames::Fd control(open("/dev/mapper/control", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    detail::checked(control.value >= 0, "open device mapper");
    struct Cleanup {
        const char* path = nullptr;
        ~Cleanup() { if (path) umount2(path, MNT_DETACH | UMOUNT_NOFOLLOW); }
    } cleanup;
    frames::Fd base;
    for (size_t i = 0; i < roles.size(); ++i) {
        detail::Mapping mapping(control.value);
        auto tree = mapping.mount(devices[i], layout, i);
        frames::Fd target(i ? openat(base.value, roles[i], O_DIRECTORY | O_PATH | O_NOFOLLOW | O_CLOEXEC)
                            : fcntl(stage.value, F_DUPFD_CLOEXEC, 3));
        detail::checked(target.value >= 0 &&
                        !move_mount(tree.value, "", target.value, "",
                                    MOVE_MOUNT_F_EMPTY_PATH | MOVE_MOUNT_T_EMPTY_PATH),
                        "attach verified Android filesystem");
        if (!i) {
            cleanup.path = scratch.c_str();
            base.reset(open(scratch.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            detail::checked(base.value >= 0, "open Android root");
        }
    }
    frames::Fd result(open_tree(base.value, "", OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC |
                                AT_EMPTY_PATH | AT_RECURSIVE));
    detail::checked(result.value >= 0, "detach Android root");
    detail::checked(!umount2(scratch.c_str(), MNT_DETACH | UMOUNT_NOFOLLOW), "clear staging mount");
    cleanup.path = nullptr;
    return result;
}
} // namespace uke::session::rom
