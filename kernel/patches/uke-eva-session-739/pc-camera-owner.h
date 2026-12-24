/* SPDX-License-Identifier: GPL-2.0-only */
/* Include the prepared driver's ownership and publication functions.
 * Devices and hwlocks are local fixtures. No physical I/O is performed.
 */
#define SZ_1M RAM
#define SZ_64K 65536U
#define ARRAY_SIZE(x) (sizeof(x) / sizeof(*(x)))
#define __free(type)
#define RPROC_OFFLINE 0
#define dev_err_ratelimited(...) ((void)0)
#define wmb() ((void)0)
#define mb() ((void)0)
struct device_node { int phandle; };
struct device { struct device_node *of_node; int *driver; bool locked; };
struct platform_device { struct device dev; };
struct hwspinlock { bool reserved, acquired; };
struct rproc { bool lock; int state, power; };
struct eva_ipc_owner { bool published; };
static struct eva_ipc_owner fixture_owner;
static struct { int driver; } eva_ipc_driver;
static struct device_node nodes[] = { {1}, {2}, {3}, {4} };
static struct platform_device ipc_dev = { { &nodes[0], &eva_ipc_driver.driver } };
static struct platform_device cam_dev = { { &nodes[1] } };
static struct rproc remote;
static struct hwspinlock locks[2];
static int refs, maps, writes;
static bool drop_status;
static enum {
	OK, BAD_TOPOLOGY, NO_CAMERA, NO_REMOTE, BAD_LOCK, NO_LOCK, NO_SYNX,
	MAP_FAILED, LOCK_BUSY, SYNX_BUSY, IPC_BUSY, CAM_BUSY, DSP_BUSY
} fault;

static void check_exclusion(void)
{
	assert(ipc_dev.dev.locked && cam_dev.dev.locked && remote.lock);
	assert(!cam_dev.dev.driver && !remote.state && !remote.power);
	assert(locks[0].acquired && locks[1].acquired && maps == 1);
	writes++;
}

static void writel(u32 val, void *p)
{
	check_exclusion();
	if (drop_status && p == &partition(2)[7])
		return;
	*(u32 *)p = val;
}

static void memcpy_toio(void *p, const void *src, size_t bytes)
{
	check_exclusion();
	memcpy(p, src, bytes);
}

static struct device_node *of_find_node_by_path(const char *path)
{
	if (!strcmp(path, "/soc/ipclite"))
		return &nodes[0];
	if (!strcmp(path, "/soc/qcom,cam-icp"))
		return &nodes[1];
	assert(!strcmp(path, "/soc/remoteproc-cdsp@32300000"));
	return &nodes[2];
}

static struct platform_device *of_find_device_by_node(struct device_node *node)
{
	if (node == &nodes[1] && fault == NO_CAMERA)
		return NULL;
	refs++;
	return node == &nodes[0] ? &ipc_dev : &cam_dev;
}

static struct rproc *rproc_get_by_phandle(int phandle)
{
	assert(phandle == 3);
	if (fault == NO_REMOTE)
		return NULL;
	refs++;
	return &remote;
}

static struct hwspinlock *hwspin_lock_request_specific(unsigned id)
{
	assert(id == 10 || id == 11);
	if ((id == 11 && fault == NO_LOCK) || (id == 10 && fault == NO_SYNX))
		return NULL;
	assert(!locks[id - 10].reserved);
	locks[id - 10].reserved = true;
	return &locks[id - 10];
}

static int hwspin_trylock_raw(struct hwspinlock *lock)
{
	assert(lock->reserved && !lock->acquired);
	if (fault == (lock == locks ? SYNX_BUSY : LOCK_BUSY))
		return -EBUSY;
	lock->acquired = true;
	return 0;
}

static void hwspin_unlock_raw(struct hwspinlock *lock)
{
	assert(lock->acquired);
	lock->acquired = false;
}

static void hwspin_lock_free(struct hwspinlock *lock)
{
	assert(lock->reserved && !lock->acquired);
	lock->reserved = false;
}

static bool device_trylock(struct device *dev)
{
	assert(!dev->locked);
	if (fault == (dev == &ipc_dev.dev ? IPC_BUSY : CAM_BUSY))
		return false;
	dev->locked = true;
	return true;
}

static void *ioremap_wc(u32 addr, u32 size)
{
	assert(addr == EVA_IPC_BASE && size == RAM && !maps);
	if (fault == MAP_FAILED)
		return NULL;
	maps++;
	return image;
}

#define iounmap(p) do { assert((p) == image && maps == 1); maps--; } while (0)
#define platform_device_put(p) do { assert(p); refs--; } while (0)
#define rproc_put(p) platform_device_put(p)
#define eva_ipc_topology(d) ((d) && fault != BAD_TOPOLOGY)
#define of_device_is_compatible(n, s) ((n) != NULL)
#define of_parse_phandle(n, s, i) ((n) ? &nodes[3] : NULL)
#define of_property_count_u32_elems(n, s) 2
#define of_property_read_u32_index(n, s, i, p) (*(p) = 11, 0)
#define of_hwspin_lock_get_id(n, i) (fault == BAD_LOCK ? 12U : 11U)
#define platform_get_drvdata(p) (&fixture_owner)
#define device_unlock(d) do { assert((d)->locked); (d)->locked = false; } while (0)
#define mutex_trylock(l) (fault != DSP_BUSY && (*(l) = true))
#define mutex_unlock(l) do { assert(*(l)); *(l) = false; } while (0)
#define atomic_read(v) (*(v))

#include "uke-eva-ipc.h"
#include "eva-owner.h"

static void owner_test(int expected)
{
	static u32 before[RAM / 4];
	int prev = writes;

	memcpy(before, image, RAM);
	assert(eva_ipc_start(&ipc_dev.dev, false) == expected);
	assert(!ipc_dev.dev.locked && !cam_dev.dev.locked && !remote.lock && !refs && !maps);
	for (unsigned i = 0; i < 2; i++)
		assert(!locks[i].reserved && !locks[i].acquired);
	if (expected)
		assert(prev == writes && !memcmp(before, image, RAM));
}

static void exercise_owner(void)
{
	static u32 expected[RAM / 4];
	int other_driver = 1;

	assert(!prepare());
	image[(RAM - SZ_64K) / 4 + 1] = 7;
	image[(RAM - SZ_64K) / 4 + 2] = 1;
	memcpy(expected, image, RAM);
	{
		struct eva_ipc_occupancy busy;

		assert(eva_ipc_blank(image, &busy, false) == -EBUSY && busy.first == 0);
	}
	owner_test(-EBUSY); /* no adoption of a foreign table */
	memset(image, 0, RAM);
	for (fault = BAD_TOPOLOGY; fault <= DSP_BUSY; fault++)
		owner_test(fault <= BAD_LOCK ? -ENODEV : fault == MAP_FAILED ? -ENOMEM : -EBUSY);
	fault = OK;
	remote.state = 1;
	owner_test(-EBUSY);
	remote.state = 0;
	remote.power = 1;
	owner_test(-EBUSY);
	remote.power = 0;
	cam_dev.dev.driver = &other_driver;
	owner_test(-EBUSY);
	cam_dev.dev.driver = NULL;
	ipc_dev.dev.driver = &other_driver;
	owner_test(-EBUSY);
	ipc_dev.dev.driver = &eva_ipc_driver.driver;
	for (unsigned int b = 0; b < RAM / 256; b = b ? b * 2 + 1 : 1) {
		struct eva_ipc_occupancy busy;
		unsigned int word = b * 64 + 63;

		image[word] = 1;
		assert(eva_ipc_blank(image, &busy, false) == -EBUSY && busy.first == b);
		owner_test(-EBUSY);
		image[word] = 0;
	}
	puts("IPCLite occupied blocks 0 through 4095 sampled without writes");
	image[RAM / 4 - 1] = 1;
	owner_test(-EBUSY);
	image[RAM / 4 - 1] = 0;
	assert(!writes && !fixture_owner.published);
	owner_test(0);
	assert(fixture_owner.published && !memcmp(image, expected, RAM));
	assert(eva_ipc_ack(&ipc_dev.dev) == -ENOLINK);
	partition(2)[7] = 2;
	assert(!eva_ipc_ack(&ipc_dev.dev));
	image[GLOBAL / 4] = 0;
	assert(eva_ipc_ack(&ipc_dev.dev) == -ENOLINK);
	owner_test(-EBUSY);
	image[GLOBAL / 4] = 1;
	image[GLOBAL / 4 + 127] = BIT(31);
	owner_test(-EBUSY);
	image[GLOBAL / 4 + 127] = 0;
	partition(2)[DESC / 4] = 8;
	owner_test(-EBUSY);
	partition(2)[DESC / 4] = 0;
	partition(1)[7] = 2;
	owner_test(-EBUSY);
	partition(1)[7] = 1;
	image[0] ^= 1;
	owner_test(-EBADMSG);
	image[0] ^= 1;
	drop_status = true;
	assert(eva_ipc_start(&ipc_dev.dev, false) == -EIO);
	drop_status = false;
	assert(partition(2)[7] == 2);
	owner_test(0);
	assert(!memcmp(image, expected, RAM));
	assert(eva_ipc_ack(&ipc_dev.dev) == -ENOLINK);
	memset(image, 0, RAM);
	puts("EVA IPCLite cold setup, SYNX reservation, peer ACK, re-arm and ownership refusals passed");
}

/* Replay the sysfs entry point and the real pre-boot ordering. Only the
 * power, PAS, DMA and firmware endpoints below are stand-ins.
 */
struct device_attribute;
struct sm7675_eva_native {
	bool held, owner_lock, link_initialized;
	int dme_completed, dme_result, init_result, stop_result, dme_stats[2];
};
static struct sm7675_eva_native trial;
static bool respond;
static int power_ons, finishes, sessions, pairs;
static char video_byte;

static int peer_start(void)
{
	if (respond) {
		assert(fixture_owner.published && partition(2)[7] == 1);
		partition(2)[7] = 2;
	}
	return 0;
}

static void sm7675_eva_finish(struct sm7675_eva_native *eva)
{
	assert(eva->held && eva->owner_lock);
	eva->held = eva->link_initialized = false;
	finishes++;
}

#define uke_eva_pas_stage_image(...) 0
#define uke_eva_dma_prepare(...) 0
#define uke_eva_vpu5_init(...) 0
#define uke_eva_power_on(...) (power_ons++, 0)
#define uke_eva_vpu5_arm_irqs(...) 0
#define uke_eva_vpu5_start(...) peer_start()
#define dev_get_drvdata(dev) (&trial)
#define sysfs_streq(a,b) (!strcmp(a,b))
#define mutex_lock(l) do { assert(!*(l)); *(l) = true; } while (0)
#define kvmalloc(...) (&video_byte)
#define kvfree(p) ((void)(p))
#define sm7675_eva_load_video(d,v) ((v) == &video_byte ? 0 : -EINVAL)
#define try_module_get(m) true
#define uke_eva_vpu5_test_session(...) (sessions++, 0)
#define sm7675_eva_test_dme(...) (pairs++, 0)
#include "eva-session.h"

static void run_command(const char *cmd, int error)
{
	int before = finishes;
	ssize_t expected = error ? error : (ssize_t)strlen(cmd);

	assert(selftest_store(&ipc_dev.dev, NULL, cmd, strlen(cmd)) == expected);
	assert(!trial.held && !trial.owner_lock && !trial.link_initialized);
	assert(before + 1 == finishes && !refs && !maps);
}

static void exercise_session_gate(void)
{
	static const u32 offsets[] = { 0, 4096, 8192, 135168, 364544, RAM - SZ_64K, RAM };
	struct eva_ipc_occupancy busy;
	struct sm7675_eva_native saved;
	const char *check = "check-ipc";

	fixture_owner.published = false;
	writes = 0;
	saved = trial;
	for (unsigned int mask = 0; mask < 64; mask++) {
		u32 first = ~0U;

		for (unsigned int i = 0; i < 6; i++) {
			if (!(mask & BIT(i)))
				continue;
			if (first == ~0U)
				first = offsets[i] / 256;
			image[offsets[i] / 4] = 1;
			image[offsets[i + 1] / 4 - 1] = 2;
		}
		assert(eva_ipc_blank(image, &busy, true) == (mask ? -EBUSY : 0));
		assert(busy.first == first && busy.regions == mask);
		assert(selftest_store(&ipc_dev.dev, NULL, check, 9) == (mask ? -EBUSY : 9));
		assert(!writes && !fixture_owner.published && !refs && !maps);
		assert(!memcmp(&saved, &trial, sizeof(trial)));
		memset(image, 0, RAM);
	}
	for (fault = BAD_TOPOLOGY; fault <= DSP_BUSY; fault++) {
		assert(selftest_store(&ipc_dev.dev, NULL, check, 9) < 0);
		assert(!writes && !fixture_owner.published && !refs && !maps);
	}
	fault = OK;
	trial.held = true;
	assert(selftest_store(&ipc_dev.dev, NULL, check, 9) == -EBUSY);
	trial.held = false;
	trial.link_initialized = true;
	assert(selftest_store(&ipc_dev.dev, NULL, check, 9) == -EBUSY);
	trial.link_initialized = false;
	assert(!power_ons && !finishes && !sessions && !pairs && !writes);
	puts("EVA preflight: 64 occupancy masks, owner conflicts and retained links passed");
	run_command("run", 0);
	assert(!writes && !fixture_owner.published && power_ons == 1);
	fault = LOCK_BUSY;
	run_command("run-session", -EBUSY);
	assert(!writes && !sessions && power_ons == 1);
	fault = OK;
	run_command("run-session", -ENOLINK);
	run_command("run-dme-pair", -ENOLINK);
	assert(trial.dme_result == -ENOLINK);
	run_command("run-dme-video", -ENOLINK);
	assert(!pairs && !sessions && trial.dme_result == -ENOLINK);
	respond = true;
	run_command("run-session", 0);
	assert(sessions == 1 && !pairs);
	int before = writes;
	assert(selftest_store(&ipc_dev.dev, NULL, check, 9) == 9);
	assert(writes == before && partition(2)[7] == 2);
	image[GLOBAL / 4 + 1] = 1;
	assert(selftest_store(&ipc_dev.dev, NULL, check, 9) == -EBUSY);
	assert(writes == before && partition(2)[7] == 2);
	image[GLOBAL / 4 + 1] = 0;
	respond = false;
	run_command("run-dme-pair", -ENOLINK);
	assert(!pairs && trial.dme_result == -ENOLINK);
	respond = true;
	run_command("run-dme-pair", 0);
	run_command("run-dme-video", 0);
	assert(pairs == 2 && trial.dme_result == 0);
	memset(image, 0, RAM);
	puts("SYS_INIT isolation and session, DME pair and video entry gates passed");
}
