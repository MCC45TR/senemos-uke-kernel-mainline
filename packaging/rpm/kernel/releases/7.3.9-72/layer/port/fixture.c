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

#include <stdlib.h>
typedef uint8_t u8;
typedef long long s64;
#define NSEC_PER_SEC 1000000000ULL
#define S16_MAX INT16_MAX
#define S16_MIN INT16_MIN
#define BIT(n) (1U << (n))
#define DIV_ROUND_CLOSEST_ULL(x,y) (((x) + (y)/2) / (y))
#define uke_battery_manager(d) ((d)->b)
#define symbol_get(s) (provider ? (s) : NULL)
#define symbol_put(s) ((void)0)
struct device_attribute;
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
	struct uke_pair_log *pair_log;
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
static bool provider = true, known = true;
static u64 adsp_boot = 555;
static u64 qcom_uke_adsp_manifest(u8 *digest);
#include "driver.inc"

static u64 qcom_uke_adsp_manifest(u8 *digest)
{
	memcpy(digest, uke_gauge_profiles[0].digest, 32);
	if (!known) digest[31] ^= 1;
	return adsp_boot;
}
static struct uke_pair_log history;
static struct qcom_battmgr chip;
static struct device dev = { &chip };
static unsigned int calls, fault;
static u32 reply[300];
static char line[4096];
static const u32 *expected;
enum failure { OK, TRANSPORT, INSTANCE, GEN, FIRMWARE, SOURCE, SETTINGS, SIGNAL,
	       SUSPEND, REMOVE, DOWN, DESYNC, TIMEOUT, UNCERTAIN, REBOOT };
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
	assert(!fcc && b->lock && r->hdr.opcode == (obs->kind == UKE_OBSERVE_CAPACITY ? 0x30 : 0x50));
	assert(qcom_battmgr_uke_observation_request_valid(r, len, obs->kind));
	assert(qcom_battmgr_uke_oem_status_property(r->property, obs) == (r->hdr.opcode == 0x50));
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
		case REBOOT: adsp_boot++; break;
		case OK: break;
		}
	}
	return 0;
}

static void run(int kind, int error, unsigned int count, const char *result)
{
	chip = (struct qcom_battmgr) {
		.variant = QCOM_BATTMGR_UKE, .service_up = true,
		.pair_log = &history,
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
	{ UKE_OBSERVE_XM_FRACTION, 2, {57,58},
	  PREFIX "57 58\n" },
	{ UKE_OBSERVE_XM_DEPTH, 2, {241,242},
	  PREFIX "241 242\n" },
	{ UKE_OBSERVE_XM_HEALTH, 1, {244},
	  PREFIX "244\n" },
	{ UKE_OBSERVE_XM_THERMAL_TIME, 3, {258,259,260},
	  PREFIX "258 259 260\n" },
	{ UKE_OBSERVE_XM_SMART_POLICY, 2, {119,120},
	  PREFIX "119 120\n" },
	{ UKE_OBSERVE_XM_MEAN, 2, {140,141},
	  PREFIX "-80 -2\n" },
	{ UKE_OBSERVE_XM_REMAINING, 1, {149},
	  PREFIX "149\n" },
	{ UKE_OBSERVE_XM_DESIGN, 1, {179},
	  PREFIX "179\n" },
	{ UKE_OBSERVE_XM_CHARGE, 2, {187,236},
	  PREFIX "187 236\n" },
	{ UKE_OBSERVE_XM_PUMP, 4, {40,42,43,44},
	  PREFIX "40 42 43 44\n" },
	{ UKE_OBSERVE_XM_USB_LINES, 6, {248,249,250,251,254,255},
	  PREFIX "248 249 250 251 254 255\n" },
	{ UKE_OBSERVE_XM_PAIRED_DESIGN, 7, {222,223,179,180,218,219,231},
	  PREFIX "4100000 4090000 179 180 218 219 231\n" },
	{ UKE_OBSERVE_XM_QBG, 1, {266},
	  PREFIX "266\n" },
	{ UKE_OBSERVE_XM_CHARGER_STATUS, 3, {6,10,12},
	  PREFIX "6 10 12\n" },
	{ UKE_OBSERVE_XM_NTC_PARAMETERS, 6, {13,14,15,16,17,18},
	  PREFIX "13 14 15 16 17 18\n" },
	{ UKE_OBSERVE_XM_CONNECTOR_STATUS, 5, {56,128,246,247,253},
	  PREFIX "56 128 246 247 253\n" },
	{ UKE_OBSERVE_XM_AFP_TEMPERATURE, 1, {125},
	  PREFIX "125\n" },
	{ UKE_OBSERVE_XM_GAUGE_MODEL, 5, {190,191,192,193,195},
	  PREFIX "190 191 192 193 195\n" },
	{ UKE_OBSERVE_XM_SECOND_PEAK, 1, {199},
	  PREFIX "199\n" },
	{ UKE_OBSERVE_XM_PORT_POLICY, 4, {113,112,129,134},
	  PREFIX "113 112 129 134\n" },
	{ UKE_OBSERVE_XM_PEN_HALL, 6, {100,101,102,103,104,105},
	  PREFIX "100 101 102 103 104 105\n" },
	{ UKE_OBSERVE_XM_PEN_TX, 5, {97,98,99,106,107},
	  PREFIX "97 98 99 106 107\n" },
};

static void assert_features(const char *result)
{
	unsigned int old = calls;

	assert(uke_gauge_features_show(&dev, NULL, line) == (int)strlen(result));
	assert(!strcmp(line, result) && calls == old);
}

static void assert_history(int error, const char *result)
{
	int n;
	unsigned int old = calls;

	line[0] = 0;
	n = uke_imbalance_history_show(&dev, NULL, line);
	assert(n == (error ? error : (int)strlen(result)));
	assert(!strcmp(line, result) && calls == old);
}

static void pairs(void)
{
	static const u32 ids[] = {222,223,220,221,224,225,182,210,194,217,183,211,184,212,186,213};
	static const u32 capacity[] = {18,17};
	unsigned int failed = 0;

	for (unsigned int p = 0; p < 300; p++) {
		bool allowed = false;

		for (unsigned int i = 0; i < ARRAY_SIZE(ids); i++)
			allowed |= ids[i] == p;
		assert(uke_snapshot_valid(UKE_OBSERVE_PAIR, 0x50, p) == allowed);
		assert(!uke_snapshot_valid(UKE_OBSERVE_PAIR, 0x51, p));
		assert(!uke_snapshot_valid(UKE_OBSERVE_PAIR, 0x30, p));
		assert(uke_snapshot_valid(UKE_OBSERVE_CAPACITY, 0x30, p) == (p == 18 || p == 17));
		assert(!uke_snapshot_valid(UKE_OBSERVE_CAPACITY, 0x50, p));
		assert(!uke_snapshot_valid(UKE_OBSERVE_CAPACITY, 0x31, p));
	}
	provider = false;
	assert_features("1 unavailable 0 1\n");
	run(UKE_OBSERVE_PAIR, -EOPNOTSUPP, 0, "");
	provider = true;
	known = false;
	assert_features("1 unknown 0 1\n");
	run(UKE_OBSERVE_DUAL_AGING, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_DUAL_STATE, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_PAIR, -EOPNOTSUPP, 0, "");
	expected = capacity;
	reply[18] = 8703000;
	reply[17] = 8850000;
	run(UKE_OBSERVE_CAPACITY, 0, 2, "9834\n");
	reply[18] = 10001;
	reply[17] = 10000;
	run(UKE_OBSERVE_CAPACITY, 0, 2, "10001\n");
	reply[18] = INT_MAX;
	reply[17] = 1;
	run(UKE_OBSERVE_CAPACITY, 0, 2, "21474836470000\n");
	reply[17] = 0;
	run(UKE_OBSERVE_CAPACITY, -ENODATA, 2, "");
	reply[17] = 32;
	reply[18] = 0;
	run(UKE_OBSERVE_CAPACITY, -ENODATA, 1, "");
	reply[18] = UINT32_MAX;
	run(UKE_OBSERVE_CAPACITY, -ENODATA, 1, "");
	reply[18] = 1;
	run(UKE_OBSERVE_CAPACITY, 0, 2, "313\n");
	known = true;
	uke_dual_gauge_304_observe = false;
	assert_features("1 global-3.0.304.0 1 0\n");
	run(UKE_OBSERVE_PAIR, -EOPNOTSUPP, 0, "");
	assert_history(-EOPNOTSUPP, "");
	uke_dual_gauge_304_observe = true;
	assert_features("1 global-3.0.304.0 1 1\n");
	assert_history(-ENODATA, "");
	expected = ids;
	reply[220] = 100000; reply[221] = 200000;
	reply[224] = 27; reply[225] = 28;
	reply[182] = 3200; reply[210] = 3100;
	reply[194] = 8000; reply[217] = 7900;
	run(UKE_OBSERVE_PAIR, 0, 16,
	    PREFIX "4100000 4090000 100000 200000 27 28 3200 3100 8000 7900 4000 3900 98 94 0 11"
	    " 10000 -1 100 100 100 4 0 0 0 -1 -1 0\n");
	assert_history(0, "1 77 8 1 2 31 1\n102 10000 -1 100 100 100 4 0\n");
	reply[222] -= 10000; reply[223] += 5000;
	reply[220] += 200000; reply[221] -= 100000;
	reply[182] -= 5; reply[210] += 1;
	calls = 0;
	now += 100000000;
	assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_PAIR) > 0);
	assert(strstr(line, " -5000 -1 94 100 100 4 100000002 5 -1 50000 50000 0\n"));
	assert_history(0, "1 77 8 1 2 31 2\n102 10000 -1 100 100 100 4 0\n"
			  "100000104 -5000 -1 94 100 100 4 0\n");
	u32 next[16];
	memcpy(next, history.last, sizeof(next));
	next[PAIR_I] -= 100000;
	next[PAIR_V] += 2000;
	assert(uke_step_uohm(history.last, next, 0) == 20000);
	next[PAIR_T]++;
	assert(uke_step_uohm(history.last, next, 0) == -1);
	next[PAIR_T]--;
	next[PAIR_SOC]++;
	assert(uke_step_uohm(history.last, next, 0) == -1);
	next[PAIR_SOC]--;
	next[PAIR_V] -= 4000;
	assert(uke_step_uohm(history.last, next, 0) == -1);
	next[PAIR_V] += 4000;
	next[PAIR_I] = 299000;
	assert(uke_step_uohm(history.last, next, 0) == -1);
	next[PAIR_I] = -500000;
	assert(uke_step_uohm(history.last, next, 0) == -1);
	reply[222] += 5000;
	reply[220] -= 50000;
	now += NSEC_PER_SEC;
	calls = 0;
	assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_PAIR) > 0);
	assert(strstr(line, " 1000000002 0 0 -1 -1 0\n"));
	reply[224] = 25; reply[225] = 50; reply[220] = -500000;
	for (unsigned int i = 0; i < 20; i++) {
		calls = 0;
		now += 100;
		assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_PAIR) > 0);
		assert(strstr(line, " -1 -1 7\n"));
	}
	assert(history.count == 16 && history.head == 7);
	assert(uke_imbalance_history_show(&dev, NULL, line) > 0);
	assert(strstr(line, "1 77 8 1 2 31 16\n1100000616 "));
	assert(strstr(line, "1100002146 "));
	chip.transaction.settings_generation++;
	assert_history(-ENODATA, "");
	chip.transaction.settings_generation--;
	adsp_boot++;
	assert_history(-ENODATA, "");
	calls = 0;
	assert(uke_snapshot_show(&dev, line, UKE_OBSERVE_PAIR) > 0);
	assert(history.count == 1 && strstr(line, " 0 0 0 -1 -1 7\n"));
	privileged = false;
	assert_history(-EACCES, "");
	assert(uke_gauge_features_show(&dev, NULL, line) == -EACCES);
	privileged = true;
	reply[224] = INT_MAX - 1;
	run(UKE_OBSERVE_PAIR, -ENODATA, 5, "");
	reply[224] = 27;
	struct uke_pair_log saved = history;

	for (unsigned int pass = 0; pass < 2; pass++) {
		int kind = pass ? UKE_OBSERVE_PAIR : UKE_OBSERVE_CAPACITY;

		expected = pass ? ids : capacity;
		for (fault = 1; fault <= uke_snapshots[kind].count; fault++) {
			for (inject = TRANSPORT; inject <= (pass ? REBOOT : UNCERTAIN); inject++) {
				int err = inject == TIMEOUT ? -ETIMEDOUT : inject == SIGNAL ? -EINTR :
					  inject == TRANSPORT ? -EIO : inject == UNCERTAIN ? -EPIPE : -EAGAIN;
				run(kind, err, fault, "");
				assert(!memcmp(&saved, &history, sizeof(history)));
				failed++;
			}
		}
	}
	printf("PASS pair diagnostics, history, capacity and %u interrupted series\n", failed);
}

int main(void)
{
	unsigned int failures = 0;
	for (unsigned int n = 5; n < ARRAY_SIZE(cases); n++)
		for (unsigned int j = 0; j < cases[n].count; j++)
			reply[cases[n].ids[j]] = cases[n].ids[j];
	reply[140] = -80; reply[141] = -2;
	known = false;
	run(UKE_OBSERVE_XM_DEPTH, -EOPNOTSUPP, 0, "");
	known = true;
	run(UKE_OBSERVE_XM_PAIRED_DESIGN, -EOPNOTSUPP, 0, "");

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
	run(UKE_OBSERVE_XM_PEN_HALL, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_XM_PEN_TX, -EOPNOTSUPP, 0, "");
	uke_focus_pen_304_observe = true;
	known = false;
	run(UKE_OBSERVE_XM_PEN_HALL, -EOPNOTSUPP, 0, "");
	known = true;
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
		if (uke_snapshots[kind].global) {
			fault = cases[i].count;
			inject = REBOOT;
			run(kind, -EAGAIN, fault, "");
		}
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
	reply[99] = reply[106] = reply[107] = 0;
	run(UKE_OBSERVE_PEN_DOCK, 0, 3, "1 8 1 2 0 0 0\n");
	expected = (u32[]){35,36,37,38,39,41};
	run(UKE_OBSERVE_PUMPS, 0, 6, "1 8 1 2 31 0 0 0 0 0 0\n");
	expected = (u32[]){110};
	run(UKE_OBSERVE_SHUTDOWN_DELAY, 0, 1, "1 8 1 2 31 0\n");
	pairs();
	printf("PASS 27 gauge records, %u interrupted series, admission, ranges and 4 legacy records\n", failures);
	return 0;
}
