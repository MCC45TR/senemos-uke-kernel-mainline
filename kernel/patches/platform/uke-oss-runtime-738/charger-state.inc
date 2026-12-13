// SPDX-License-Identifier: GPL-2.0-or-later
/* Exercise the SPI driver's supply callback with real command and reply logic. */
struct nvt_uke_touch {
	struct nvt_uke_io io;
	bool booted, charger_known, charger_online;
};
struct power_supply { bool held; };
union power_supply_propval { int intval; };
enum { POWER_SUPPLY_PROP_ONLINE };
static struct power_supply supply;
static int supply_state, offline, missing, error;
static unsigned queries, warnings;
#define nvt_ready(t) (offline)
#define dev_warn_ratelimited(...) ((void)++warnings)

static struct power_supply *power_supply_get_by_name(const char *name)
{
	assert(!strcmp(name, "qcom-battmgr-usb") && !supply.held);
	queries++;
	if (missing)
		return NULL;
	supply.held = true;
	return &supply;
}

static int power_supply_get_property(struct power_supply *s, int property,
				     union power_supply_propval *v)
{
	assert(s == &supply && supply.held && property == POWER_SUPPLY_PROP_ONLINE);
	v->intval = supply_state;
	return error;
}

static void power_supply_put(struct power_supply *s)
{
	assert(s == &supply && supply.held);
	supply.held = false;
}

#include "charger-under-test.h"

static void change(struct nvt_uke_touch *t, int online, unsigned failed)
{
	command = 16;
	supply_state = enabled = online;
	fault = failed;
	stage = reads = writes = guards = queries = warnings = 0;
	nvt_apply_charger(t);
	assert(!supply.held);
}

static void charger_state(const struct nvt_uke_io *io)
{
	unsigned int cases = 0;

	for (unsigned int original = 0; original <= 1; original++)
	for (unsigned int failed = 1; failed <= 17; failed++)
	for (unsigned int next = 0; next <= 1; next++) {
		struct nvt_uke_touch t = { .io = *io, .booted = true };

		if (failed > 6 && failed <= 10)
			continue;
		change(&t, original, 0);
		assert(t.charger_known && t.charger_online == original && writes == 2);
		change(&t, !original, failed);
		assert(queries == 1 && warnings == (failed > 6));
		if (t.charger_known)
			fprintf(stderr, "error stage=%u cached=%u requested=%u\n",
				failed, t.charger_online, !original);
		assert(!t.charger_known);
		change(&t, next, 0);
		assert(writes == 2 && reads == 2 && !warnings);
		assert(t.charger_known && t.charger_online == next);
		change(&t, next, 0);
		assert(queries == 1 && !writes && !reads);
		cases++;
	}
	assert(cases == 52);
	for (unsigned int n = 0; n < 6; n++) {
		struct nvt_uke_touch t = { .io = *io, .booted = n != 0, .charger_known = true };

		offline = n == 1;
		missing = n == 2;
		error = n == 3 ? -EAGAIN : 0;
		change(&t, n == 4 ? -1 : n == 5 ? 2 : 1, 0);
		assert(t.charger_known && !t.charger_online && !reads && !writes);
		assert(queries == (n >= 2));
	}
	puts("NT36532: 52 charger transitions and 6 unavailable supply cases passed");
}
