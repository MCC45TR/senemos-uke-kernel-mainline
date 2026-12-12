// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint32_t u32;
#define READ_ONCE(v) (v)
#define IS_ALIGNED(x, n) (((x) & ((n) - 1)) == 0)

struct vfsmount { unsigned int id; };
struct drm_device { struct vfsmount *huge; };

static struct vfsmount *drm_gem_get_huge_mnt(struct drm_device *dev)
{
	return dev->huge;
}
