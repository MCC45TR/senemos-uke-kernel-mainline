// SPDX-License-Identifier: GPL-2.0-only
// Only the versioned maintenance binary supports the offline trial volume.
#pragma once
#include <linux/loop.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>

static bool trial_volume(int fd, const char* path) {
    constexpr char dir[] = "/var/tmp/uke-hwkm-trial";
    constexpr char file[] = "/var/tmp/uke-hwkm-trial/volume.luks";
    struct stat parent{}, backing{}, block{};
    loop_info64 info{};
    char expected[48]{};
    if (lstat(dir, &parent) || !S_ISDIR(parent.st_mode) || parent.st_uid ||
        (parent.st_mode & 07777) != 0700 ||
        lstat(file, &backing) || !S_ISREG(backing.st_mode) || backing.st_uid ||
        backing.st_nlink != 1 || (backing.st_mode & 07777) != 0600 ||
        backing.st_size != 64 * 1024 * 1024 ||
        fstat(fd, &block) || !S_ISBLK(block.st_mode) || major(block.st_rdev) != 7 ||
        ioctl(fd, LOOP_GET_STATUS64, &info) || info.lo_offset || info.lo_sizelimit ||
        info.lo_device != backing.st_dev || info.lo_inode != backing.st_ino)
        return false;
    std::snprintf(expected, sizeof(expected), "/dev/loop%u", info.lo_number);
    return !std::strcmp(path, expected);
}
