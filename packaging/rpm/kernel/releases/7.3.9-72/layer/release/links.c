// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the production function with independent consumer/parent lifetimes. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
enum { DL_DEV_NO_DRIVER, DL_DEV_PROBING, DL_DEV_DRIVER_BOUND, DL_DEV_UNBINDING };
enum { FWNODE_FLAG_NEEDS_CHILD_BOUND_ON_ADD, FWNODE_FLAG_NOT_DEVICE, FWNODE_FLAG_INITIALIZED };
enum { FWLINK_FLAG_IGNORE = 1, FW_DEVLINK_FLAGS_PERMISSIVE = 0x180 };
struct fwnode_handle { unsigned flags; };
struct fwnode_link { struct fwnode_handle *consumer; u32 flags; };
struct device { struct fwnode_handle *fwnode; struct { int status; } links; };
static int locked, calls, warnings, puts_count, cycles;
static u32 last_flags;
static struct device *provider;
static bool fail;
static void device_links_write_lock(void) { assert(!locked); locked = 1; }
static void device_links_write_unlock(void) { assert(locked); locked = 0; }
static bool device_link_add(struct device *c, struct device *s, u32 flags)
{
	assert(!locked && s == provider && c != s);
	last_flags = flags;
	calls++;
	return !fail;
}
static void put_device(struct device *s) { assert(s == provider); puts_count++; }
#define fwnode_test_flag(f, bit) ((f)->flags & (1u << (bit)))
#define fwnode_is_ancestor_of(a, b) ((a) == (b))
#define __fw_devlink_relax_cycles(c, s) (assert(locked && (c) != (s)), cycles++, false)
#define __fwnode_link_cycle(l) ((void)(l))
#define fw_devlink_get_flags(f) (0x22u | (f))
#define get_dev_from_fwnode(s) provider
#define fwnode_get_next_parent_dev(s) provider
#define fwnode_init_without_drv(s) false
#define fwnode_ancestor_init_without_drv(s) false
#define pr_debug(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define dev_err(...) (warnings++)
#include "links.inc"
int main(void)
{
	struct fwnode_handle child = {0}, parent = {0}, supplier = {0};
	struct fwnode_link link = {&child, 0};
	struct device dev = {&parent, {DL_DEV_DRIVER_BOUND}}, sup = {&supplier, {DL_DEV_NO_DRIVER}};
	provider = &sup;
	assert(!fw_devlink_create_devlink(&dev, &supplier, &link));
	assert(!calls && !warnings && !locked && !cycles && !puts_count);
	assert(link.consumer == &child && link.flags == 0);
	dev.links.status = DL_DEV_NO_DRIVER;
	assert(!fw_devlink_create_devlink(&dev, &supplier, &link));
	assert(calls == 1 && last_flags == FW_DEVLINK_FLAGS_PERMISSIVE);
	dev.links.status = DL_DEV_PROBING;
	assert(!fw_devlink_create_devlink(&dev, &supplier, &link));
	assert(calls == 2 && last_flags == FW_DEVLINK_FLAGS_PERMISSIVE);
	dev.fwnode = &child;
	dev.links.status = DL_DEV_DRIVER_BOUND;
	assert(!fw_devlink_create_devlink(&dev, &supplier, &link));
	assert(calls == 3 && last_flags == 0x22 && puts_count == 3 && !locked);
	fail = true;
	assert(fw_devlink_create_devlink(&dev, &supplier, &link) == -EINVAL);
	assert(calls == 4 && warnings == 1 && puts_count == 4);
	dev.fwnode = &parent;
	dev.links.status = DL_DEV_PROBING;
	assert(fw_devlink_create_devlink(&dev, &supplier, &link) == -EINVAL);
	assert(calls == 5 && warnings == 2 && puts_count == 5);
	provider = NULL;
	dev.fwnode = &child;
	assert(fw_devlink_create_devlink(&dev, &supplier, &link) == -EAGAIN);
	assert(calls == 5 && !locked && cycles == 6);
	puts("PASS fw_devlink expired proxy, real consumer, probe, missing and rejected supplier");
}
