// SPDX-License-Identifier: MIT
#pragma once

#include <linux/fs.h>
#include <sys/ioctl.h>

namespace uke::boot {

// The caller verifies partition identity and holds an exclusive block
// device open. Never apply this to the whole UFS logical unit.
inline bool set_partition_readonly(int fd)
{
    int value = 1;
    if (ioctl(fd, BLKROSET, &value) != 0)
        return false;
    value = 0;
    return ioctl(fd, BLKROGET, &value) == 0 && value == 1;
}

} // namespace uke::boot
