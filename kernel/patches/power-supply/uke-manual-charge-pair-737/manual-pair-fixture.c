// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
typedef uint64_t u64;

enum {
	CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS = 1,
	QCOM_BATTMGR_UKE = 4,
	PMIC_GLINK_OWNER_BATTMGR = 0x800a,
	PMIC_GLINK_REQ_RESP = 1,
	BATTMGR_CHG_CTRL_LIMIT_EN = 0x48,
	BATTMGR_BAT_PROPERTY_GET = 0x30,
	BATT_PRESENT = 2, BATT_HEALTH = 3,
	POWER_SUPPLY_HEALTH_GOOD = 1,
	UKE_INPUT_SUSPEND_GET = 0x50,
	UKE_XM_CC_SHORT_VBUS = 126, UKE_XM_PACK_AUTHENTIC = 4,
};
#define NSEC_PER_SEC 1000000000ULL
#define IS_ENABLED(option) (option)
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define cpu_to_le32(num) (num)
#define le32_to_cpu(num) (num)
#define WRITE_ONCE(obj, value) ((obj) = (value))
#define lockdep_assert_held(lock) ((void)(lock))
#define spin_lock_irqsave(lock, flags) ((void)(lock), (flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(lock), (void)(flags))

struct qcom_battmgr_charge_ctrl_request {
	struct { u32 owner, type, opcode; } hdr;
	u32 enable, target_soc, delta_soc;
};

struct qcom_battmgr_uke_transaction {
	u64 instance_ns;
	u32 generation, firmware_generation, source_generation, settings_generation;
	bool desynced, suspended, removing;
	int lock;
};

struct qcom_battmgr_uke_settings {
	u64 instance, received_ns;
	u32 generation, firmware, source, settings_generation, enabled, start, end;
};

struct qcom_battmgr_uke_protection {
	u32 enabled, moisture;
};

struct qcom_battmgr {
	struct qcom_battmgr_uke_transaction transaction;
	struct { bool preconfigured_uncertain; } control;
	struct { bool inhibit_uncertain, wet_latched; u32 faults; } protection;
	struct { bool present; } info;
	struct { u32 health; } status;
	struct {
		u64 began_ns;
		u32 generation, firmware, source, settings, start, end;
		bool armed, uncertain;
	} manual_pair;
	int variant, lock;
	bool service_up;
};

static unsigned int writes;
static u32 fitted_start, fitted_end;
static bool cap_enabled, adapter_changed, reported_wet, shorted, anonymous_pack;
static bool active_lease, unreadable_after, wrong_after, timed_out;
static u64 fake_now;

static u64 ktime_get_boottime_ns(void)
{
	return fake_now;
}

static bool qcom_battmgr_uke_control_live(struct qcom_battmgr *battmgr, bool owner)
{
	assert(battmgr->service_up && !owner);
	return active_lease;
}

static int qcom_battmgr_uke_settings_read(struct qcom_battmgr *battmgr,
					  struct qcom_battmgr_uke_settings *out, bool before)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	if (!before && unreadable_after)
		return -EIO;
	*out = (struct qcom_battmgr_uke_settings) {
		.instance = tx->instance_ns, .generation = tx->generation,
		.firmware = tx->firmware_generation, .source = tx->source_generation,
		.settings_generation = tx->settings_generation, .enabled = cap_enabled,
		.start = fitted_start, .end = !before && wrong_after ? 91 : fitted_end,
	};
	return 0;
}

static int qcom_battmgr_request_property(struct qcom_battmgr *battmgr, u32 opcode,
					 u32 property, u32 value)
{
	assert(battmgr->service_up && !value && opcode == BATTMGR_BAT_PROPERTY_GET);
	assert(property == BATT_PRESENT || property == BATT_HEALTH);
	return 0;
}

static int qcom_battmgr_uke_protection_read(struct qcom_battmgr *battmgr,
					    struct qcom_battmgr_uke_protection *result)
{
	assert(battmgr->service_up);
	result->enabled = 0;
	result->moisture = reported_wet;
	return 0;
}

static int qcom_battmgr_uke_oem_status_read(struct qcom_battmgr *battmgr,
					  u32 opcode, u32 property, u32 *value)
{
	assert(opcode == UKE_INPUT_SUSPEND_GET);
	switch (property) {
	case UKE_XM_CC_SHORT_VBUS:
		*value = shorted;
		return 0;
	case UKE_XM_PACK_AUTHENTIC:
		if (adapter_changed) {
			battmgr->transaction.generation++;
			battmgr->transaction.source_generation++;
		}
		*value = !anonymous_pack;
		return 0;
	default:
		assert(false);
		return -EINVAL;
	}
}

static bool qcom_battmgr_uke_manual_pair_matches(struct qcom_battmgr *battmgr,
					const struct qcom_battmgr_charge_ctrl_request *msg);

static int qcom_battmgr_request(struct qcom_battmgr *battmgr,
			       struct qcom_battmgr_charge_ctrl_request *msg, unsigned int length)
{
	assert(length == sizeof(*msg));
	assert(msg->hdr.opcode == BATTMGR_CHG_CTRL_LIMIT_EN);
	assert(qcom_battmgr_uke_manual_pair_matches(battmgr, msg));
	assert(battmgr->manual_pair.uncertain);
	msg->enable = 0;
	assert(!qcom_battmgr_uke_manual_pair_matches(battmgr, msg));
	msg->enable = 1;
	msg->delta_soc++;
	assert(!qcom_battmgr_uke_manual_pair_matches(battmgr, msg));
	msg->delta_soc--;
	fake_now += 6 * NSEC_PER_SEC;
	assert(!qcom_battmgr_uke_manual_pair_matches(battmgr, msg));
	fake_now -= 6 * NSEC_PER_SEC;
	writes++;
	if (timed_out)
		return -ETIME;
	battmgr->transaction.settings_generation++;
	fitted_end = msg->target_soc;
	fitted_start = fitted_end - msg->delta_soc;
	return 0;
}

#include "manual-pair.inc"

static struct qcom_battmgr fresh(void)
{
	writes = 0;
	fitted_start = 70;
	fitted_end = 80;
	cap_enabled = true;
	adapter_changed = reported_wet = shorted = anonymous_pack = active_lease = false;
	unreadable_after = wrong_after = timed_out = false;
	fake_now = NSEC_PER_SEC;
	return (struct qcom_battmgr) {
		.transaction = {
			.instance_ns = 23, .generation = 2,
			.firmware_generation = 3, .source_generation = 4,
		}, .info = { .present = true },
		.status = { .health = POWER_SUPPLY_HEALTH_GOOD },
		.service_up = true, .variant = QCOM_BATTMGR_UKE,
	};
}

int main(void)
{
	struct qcom_battmgr device = fresh();

	assert(!qcom_battmgr_uke_manual_pair(&device, 90, 100));
	assert(fitted_start == 90 && fitted_end == 100 && writes == 1);
	assert(!qcom_battmgr_uke_manual_pair(&device, 70, 80));
	assert(fitted_start == 70 && fitted_end == 80 && writes == 2);
	assert(device.transaction.source_generation == 4);
	assert(!device.manual_pair.armed && !device.manual_pair.uncertain);

	device = fresh();
	reported_wet = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EACCES && !writes);
	device = fresh();
	shorted = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EACCES && !writes);
	device = fresh();
	anonymous_pack = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EACCES && !writes);
	device = fresh();
	cap_enabled = false;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EOPNOTSUPP && !writes);
	device = fresh();
	device.status.health = 0;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -ERANGE && !writes);
	device = fresh();
	active_lease = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EBUSY && !writes);
	device = fresh();
	adapter_changed = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -ESTALE && !writes);
	device = fresh();
	timed_out = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -ETIME && writes == 1);
	assert(qcom_battmgr_uke_manual_pair(&device, 70, 80) == -EUCLEAN && writes == 1);
	device = fresh();
	wrong_after = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EREMOTEIO && writes == 1);
	assert(qcom_battmgr_uke_manual_pair(&device, 70, 80) == -EUCLEAN && writes == 1);
	device = fresh();
	unreadable_after = true;
	assert(qcom_battmgr_uke_manual_pair(&device, 90, 100) == -EIO && writes == 1);
	assert(qcom_battmgr_uke_manual_pair(&device, 70, 80) == -EUCLEAN && writes == 1);
	puts("Manual pair dispatcher: 90/100, connected return to 70/80, refusal and uncertainty cases passed");
	return 0;
}
