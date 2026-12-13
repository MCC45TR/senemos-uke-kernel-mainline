/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define guard(type) fixture_guard
#define fixture_guard(lock) do { assert(!*(lock)); *(lock) = true; } while (0)

typedef uint32_t u32;
enum { BATTMGR_BAT_PROPERTY_GET = 0x30 };
enum { BATT_STATUS, BATT_CURR_NOW, BATT_CAPACITY, BATT_CHG_CTRL_EN, BATT_CHG_CTRL_END_THR };
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
       POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
       POWER_SUPPLY_STATUS_FULL };

union power_supply_propval { int intval; };
struct qcom_battmgr {
	bool lock;
	unsigned int generation;
	struct { unsigned int status, percent; int current_now; } status;
	struct { unsigned int charge_ctrl_end; } info;
	struct { bool enabled; } control;
};

static struct qcom_battmgr manager;
static unsigned int calls, fail_at, epoch_at, raw_status, percent, cap;
static int current;
static bool enabled;

static u32 qcom_battmgr_uke_generation(struct qcom_battmgr *battmgr)
{
	assert(battmgr->lock);
	return battmgr->generation;
}

static int qcom_battmgr_request_property(struct qcom_battmgr *battmgr, unsigned int op,
					unsigned int property, int value)
{
	assert(battmgr->lock && op == BATTMGR_BAT_PROPERTY_GET && !value);
	assert(property == calls++);
	if (calls == epoch_at)
		battmgr->generation++;
	if (calls == fail_at)
		return -EAGAIN;
	switch (property) {
	case BATT_STATUS: battmgr->status.status = raw_status; break;
	case BATT_CURR_NOW: battmgr->status.current_now = current; break;
	case BATT_CAPACITY: battmgr->status.percent = percent; break;
	case BATT_CHG_CTRL_EN: battmgr->control.enabled = enabled; break;
	case BATT_CHG_CTRL_END_THR: battmgr->info.charge_ctrl_end = cap; break;
	default: assert(false);
	}
	return 0;
}

#include "actual-charge-status.inc"

static void reset(void)
{
	manager = (struct qcom_battmgr){ .generation = 6, .status.percent = 82,
					 .info.charge_ctrl_end = 80 };
	calls = fail_at = epoch_at = 0;
	raw_status = POWER_SUPPLY_STATUS_CHARGING;
	current = -128177;
	percent = 82;
	cap = 80;
	enabled = true;
}

static void check(int error, int status, unsigned int count)
{
	union power_supply_propval value = { .intval = -1 };

	assert(qcom_battmgr_uke_get_charge_status(&manager, &value) == error);
	assert(value.intval == status && calls == count);
	if (!error)
		assert(manager.status.status == raw_status);
}

int main(void)
{
	const int charging = POWER_SUPPLY_STATUS_CHARGING;
	const int full = POWER_SUPPLY_STATUS_FULL;

	reset(); check(0, full, 5);
	reset(); current = 0; percent = 80; check(0, full, 5);
	reset(); current = 24170; check(0, charging, 2);
	reset(); current = 1; check(0, charging, 2);
	reset(); raw_status = full; check(0, full, 1);
	reset(); raw_status = POWER_SUPPLY_STATUS_DISCHARGING;
	check(0, POWER_SUPPLY_STATUS_DISCHARGING, 1);
	reset(); manager.status.percent = 79; check(0, charging, 1);
	reset(); manager.status.percent = UINT32_MAX; check(0, charging, 1);
	reset(); manager.info.charge_ctrl_end = 100; check(0, charging, 1);
	reset(); manager.info.charge_ctrl_end = 0; check(0, charging, 1);
	reset(); percent = 79; check(0, charging, 5);
	reset(); cap = 90; check(0, charging, 5);
	reset(); enabled = false; check(0, charging, 5);
	reset(); fail_at = 1; check(-EAGAIN, -1, 1);
	for (unsigned int i = 2; i <= 5; i++) {
		reset(); fail_at = i; check(0, charging, i);
		reset(); epoch_at = i; check(0, charging, i);
	}
	puts("Capped charge status: fresh net current, cap enable and epoch confirmed without SET.");
	return 0;
}
