// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum power_supply_property {
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

union power_supply_propval {
	int intval;
};

struct qcom_battmgr_uke_settings {
	bool enabled;
	int start, end;
};

struct qcom_battmgr {
	struct qcom_battmgr_uke_settings settings;
	int error;
};

static int qcom_battmgr_uke_settings_read_mode(
	struct qcom_battmgr *battmgr, struct qcom_battmgr_uke_settings *result,
	void *probe, bool reuse)
{
	assert(!probe && reuse);
	if (battmgr->error)
		return battmgr->error;
	*result = battmgr->settings;
	return 0;
}

#include "observed-threshold.inc"

int main(void)
{
	static const int errors[] = { -EPIPE, -ETIMEDOUT, -EHOSTDOWN };
	struct qcom_battmgr manager = {
		.settings = { .enabled = true, .start = 70, .end = 90 },
	};
	union power_supply_propval value;
	unsigned int i;

	for (int prop = POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD;
	     prop <= POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD; prop++) {
		bool start = prop == POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD;

		manager.settings.enabled = true;
		manager.error = 0;
		assert(!qcom_battmgr_uke_observed_threshold(&manager, prop, &value));
		assert(value.intval == (start ? 70 : 90));
		manager.settings.enabled = false;
		assert(!qcom_battmgr_uke_observed_threshold(&manager, prop, &value));
		assert(value.intval == (start ? 0 : 100));

		value.intval = -1;
		manager.error = -ESTALE;
		assert(qcom_battmgr_uke_observed_threshold(&manager, prop, &value) == -ENODATA);
		assert(value.intval == -1);
		for (i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
			manager.error = errors[i];
			assert(qcom_battmgr_uke_observed_threshold(&manager, prop, &value) == errors[i]);
			assert(value.intval == -1);
		}
	}

	puts("Stale charge thresholds are omitted; valid values and transport errors are preserved");
	return 0;
}
