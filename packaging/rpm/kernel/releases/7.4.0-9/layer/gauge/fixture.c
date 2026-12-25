// SPDX-License-Identifier: GPL-2.0-only
/* Build the actual sysfs, admission and epoch functions around a simulated link. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint32_t u32, __le32;
typedef int32_t s32;
typedef unsigned long long u64;
#define U16_MAX UINT16_MAX
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define READ_ONCE(x) (x)
#define IS_ENABLED(x) 1
#define BUILD_BUG_ON_ZERO(x) (0 * sizeof(char[(x) ? -1 : 1]))
#define HZ 100
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define spin_lock_irqsave(l, f) do { (f) = 0; assert(!*(l)); *(l) = true; } while (0)
#define spin_unlock_irqrestore(l, f) do { assert(!(f) && *(l)); *(l) = false; } while (0)
#define lockdep_assert_held(l) assert(*(l))
#define mutex_trylock(l) ((*(l)) ? false : (*(l) = true))
#define mutex_unlock(l) (*(l) = false)
#define capable(x) privileged
#define fatal_signal_pending(x) interrupted
#define ktime_get_boottime_ns() (++now)
#define dev_get_drvdata(d) ((d)->b)
#define sysfs_emit(b, ...) snprintf(b, 4096, __VA_ARGS__)
#define sysfs_emit_at(b, n, ...) snprintf((b) + (n), 4096 - (n), __VA_ARGS__)
#define PMIC_GLINK_OWNER_BATTMGR 32778
#define PMIC_GLINK_REQ_RESP 1
#define cpu_to_le32(x) (x)
#define le32_to_cpu(x) (x)
#define QCOM_BATTMGR_UKE 1
#define qcom_battmgr_request(...) (-EPERM)
enum qcom_battmgr_uke_mifc_step { WIDE };
enum qcom_battmgr_uke_mifc_scalar_step { SCALAR };
struct pmic_glink_hdr { u32 owner, type, opcode; };
struct qcom_battmgr_uke_transaction {
	bool lock, suspended, removing, desynced, mifc_uncertain;
	u64 instance_ns;
	u32 generation, firmware_generation, source_generation, settings_generation;
	struct { struct { u32 value; } intval; } response;
};
struct qcom_battmgr {
	bool service_up, lock;
	int variant;
	struct qcom_battmgr_uke_transaction transaction;
	struct { bool wet_latched, faults; } protection;
};
struct device { struct qcom_battmgr *b; };
struct qcom_battmgr_uke_observation;
static int qcom_battmgr_uke_request(struct qcom_battmgr *, void *, size_t, bool,
				    const struct qcom_battmgr_uke_observation *);
static bool uke_dual_gauge_304_observe, uke_focus_pen_304_observe, interrupted;
static bool privileged = true;
static unsigned long jiffies;
static u64 now;
#include "driver.inc"

static struct qcom_battmgr chip;
static struct device dev = { &chip };
static unsigned int calls, fault;
static u32 reply[300];
static char line[4096];
static const u32 *expected;
enum failure { OK, TRANSPORT, INSTANCE, GEN, FIRMWARE, SOURCE, SETTINGS, SIGNAL,
	       SUSPEND, REMOVE, DOWN, DESYNC, TIMEOUT, UNCERTAIN };
static enum failure inject;

static int qcom_battmgr_uke_request(struct qcom_battmgr *b, void *data, size_t len,
				    bool fcc, const struct qcom_battmgr_uke_observation *obs)
{
	struct qcom_battmgr_property_request *r = data;
	struct qcom_battmgr_uke_transaction *tx = &b->transaction;
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(b, obs);
	spin_unlock_irqrestore(&tx->lock, flags);

	if (ret)
		return ret;
	assert(!fcc && b->lock && r->hdr.opcode == 0x50);
	assert(qcom_battmgr_uke_observation_request_valid(r, len, obs->kind));
	assert(qcom_battmgr_uke_oem_status_property(r->property, obs));
	assert(r->property == expected[calls]);
	tx->response.intval.value = reply[r->property];
	if (++calls == fault) {
		switch (inject) {
		case TRANSPORT: return -EIO;
		case INSTANCE: tx->instance_ns++; break;
		case GEN: tx->generation++; break;
		case FIRMWARE: tx->firmware_generation++; break;
		case SOURCE: tx->source_generation++; break;
		case SETTINGS: tx->settings_generation++; break;
		case SIGNAL: interrupted = true; break;
		case SUSPEND: tx->suspended = true; break;
		case REMOVE: tx->removing = true; break;
		case DOWN: b->service_up = false; break;
		case DESYNC: tx->desynced = true; break;
		case TIMEOUT: jiffies = obs->deadline; break;
		case UNCERTAIN: tx->mifc_uncertain = true; break;
		case OK: break;
		}
	}
	return 0;
}

static void run(int kind, int error, unsigned int count, const char *result)
{
	chip = (struct qcom_battmgr) {
		.variant = QCOM_BATTMGR_UKE, .service_up = true,
		.transaction = { .instance_ns = 77, .generation = 8, .firmware_generation = 1,
				 .source_generation = 2, .settings_generation = 31 },
	};
	now = 100;
	jiffies = ULONG_MAX - 10;
	interrupted = false;
	calls = 0;
	line[0] = 0;
	ssize_t ret = uke_snapshot_show(&dev, line, kind);
	assert(ret == (error ? error : (int)strlen(result)));
	assert(!strcmp(line, result) && calls == count && !chip.lock && !chip.transaction.lock);
}

#define PREFIX "1 77 8 1 2 31 101 102 "
static const struct {
	int kind;
	unsigned int count;
	u32 ids[10];
	const char *result;
} cases[] = {
	{ UKE_OBSERVE_FG_AGING, 6, {184,185,186,183,182,194}, PREFIX "98 97 0 4000 0 0\n" },
	{ UKE_OBSERVE_FG_STRESS, 5, {188,189,198,200,201}, PREFIX "-9 4500 38 12 0\n" },
	{ UKE_OBSERVE_FG_LIFETIME, 3, {205,206,207}, PREFIX "4501 40 7\n" },
	{ UKE_OBSERVE_DUAL_AGING, 8, {222,223,183,211,184,212,186,213},
	  PREFIX "4100000 4090000 4000 3900 98 94 0 11\n" },
	{ UKE_OBSERVE_DUAL_STATE, 10, {222,223,182,210,194,217,224,225,220,221},
	  PREFIX "4100000 4090000 0 3100 0 10000 -5 21 -105 78\n" },
};

int main(void)
{
	unsigned int failures = 0;

	reply[184] = 98; reply[185] = 97; reply[183] = 4000;
	reply[188] = -9; reply[189] = 4500; reply[198] = 38; reply[200] = 12;
	reply[205] = 4501; reply[206] = 40; reply[207] = 7;
	reply[222] = 4100000; reply[223] = 4090000; reply[211] = 3900;
	reply[212] = 94; reply[213] = 11; reply[210] = 3100;
	reply[217] = 10000; reply[224] = -5; reply[225] = 21;
	reply[220] = -105; reply[221] = 78;
	run(UKE_OBSERVE_DUAL_AGING, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_DUAL_STATE, -EOPNOTSUPP, 0, "");
	run(-1, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_PEN_DOCK, -EOPNOTSUPP, 0, "");
	privileged = false;
	run(UKE_OBSERVE_FG_AGING, -EACCES, 0, "");
	privileged = true;
	chip.lock = true;
	assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_FG_AGING) == -EBUSY);
	chip.variant = 0;
	assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_FG_AGING) == -EOPNOTSUPP);
	assert(!uke_snapshot_valid(UKE_OBSERVE_DUAL_AGING, 0x50, 222));
	uke_dual_gauge_304_observe = true;
	for (unsigned int i = 0; i < ARRAY_SIZE(cases); i++) {
		int kind = cases[i].kind;

		expected = cases[i].ids;
		assert(uke_snapshots[kind].count == cases[i].count);
		for (u32 p = 0; p < ARRAY_SIZE(reply); p++) {
			bool allowed = false;

			for (unsigned int n = 0; n < cases[i].count; n++)
				allowed |= expected[n] == p;
			assert(uke_snapshot_valid(kind, 0x50, p) == allowed);
			assert(!uke_snapshot_valid(kind, 0x51, p));
		}
		fault = 0;
		run(kind, 0, cases[i].count, cases[i].result);
		for (fault = 1; fault <= cases[i].count; fault++) {
			for (inject = TRANSPORT; inject <= UNCERTAIN; inject++) {
				int err = inject == TIMEOUT ? -ETIMEDOUT : inject == SIGNAL ? -EINTR :
					  inject == TRANSPORT ? -EIO : inject == UNCERTAIN ? -EPIPE : -EAGAIN;
				run(kind, err, fault, "");
				failures++;
			}
		}
	}
	fault = 0;
	expected = cases[3].ids;
	const u32 invalid[] = { 0, 3700000, 4100001, 65535000, UINT32_MAX };
	for (unsigned int n = 0; n < ARRAY_SIZE(invalid); n++) {
		for (unsigned int j = 0; j < 2; j++) {
			u32 old = reply[222 + j];

			reply[222 + j] = invalid[n];
			run(UKE_OBSERVE_DUAL_AGING, -ENODATA, j + 1, "");
			reply[222 + j] = old;
		}
	}
	assert(!uke_gauge_value_valid(184, 101) && !uke_gauge_value_valid(212, 0));
	assert(!uke_gauge_value_valid(217, 10001) && !uke_gauge_value_valid(183, 0));
	assert(!uke_gauge_value_valid(185, UINT32_MAX) && !uke_gauge_value_valid(213, INT_MAX));
	assert(!uke_gauge_value_valid(225, INT_MIN) && !uke_gauge_value_valid(186, UINT32_MAX));
	expected = (u32[]){181,182,183,194};
	run(UKE_OBSERVE_FG1, 0, 4, "1 8 1 2 31 0 0 4000 0\n");
	uke_focus_pen_304_observe = true;
	expected = (u32[]){99,106,107};
	run(UKE_OBSERVE_PEN_DOCK, 0, 3, "1 8 1 2 0 0 0\n");
	expected = (u32[]){35,36,37,38,39,41};
	run(UKE_OBSERVE_PUMPS, 0, 6, "1 8 1 2 31 0 0 0 0 0 0\n");
	expected = (u32[]){110};
	run(UKE_OBSERVE_SHUTDOWN_DELAY, 0, 1, "1 8 1 2 31 0\n");
	printf("PASS 5 gauge records, %u interrupted series, admission, ranges and 4 legacy records\n", failures);
	return 0;
}
