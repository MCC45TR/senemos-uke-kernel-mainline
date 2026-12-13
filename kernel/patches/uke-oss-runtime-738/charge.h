// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define BUILD_BUG_ON(x) _Static_assert(!(x), "size")
#define HZ 100
#define UKE_INPUT_SUSPEND_GET 0x50
#define QCOM_BATTMGR_UKE 1
#define lockdep_assert_held(p) ((void)0)
#define spin_lock_irqsave(p, f) ((void)(p), (f) = 0)
#define spin_unlock_irqrestore(p, f) ((void)(p), (void)(f))
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define sysfs_emit(buf, ...) snprintf(buf, 4096, __VA_ARGS__)
#define dev_get_drvdata(d) (&(d)->mgr)
#define capable(c) admin
#define fatal_signal_pending(t) interrupted
#define mutex_trylock(p) (!*(p) && (*(p) = true))
#define mutex_unlock(p) (*(p) = false)
struct qcom_battmgr_uke_transaction {
	u32 generation, firmware_generation, source_generation, settings_generation;
	u64 instance_ns;
	struct { struct { u32 value; } intval; } response;
	bool desynced, suspended, removing, mifc_uncertain, lock;
};
struct qcom_battmgr {
	bool lock, service_up;
	struct { bool wet_latched, faults; } protection;
	struct qcom_battmgr_uke_transaction transaction;
	int variant;
};
struct device { struct qcom_battmgr mgr; };
static unsigned long jiffies;
static bool admin, interrupted;
static int change, inject, reads;
#define __le32 u32
#define le32_to_cpu(v) (v)
#define cpu_to_le32(v) (v)
#define PMIC_GLINK_OWNER_BATTMGR 32778
#define PMIC_GLINK_REQ_RESP 1
#define IS_ENABLED(c) enabled
struct pmic_glink_hdr { u32 owner, type, opcode; };
static bool enabled = true;
