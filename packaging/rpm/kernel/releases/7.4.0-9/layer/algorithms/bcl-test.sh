#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the production helpers with synthetic power and alarm events.
set -euo pipefail
driver=$1/drivers/hwmon/qcom-bcl-hwmon.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{checks.c,checks.o,checks}; rmdir "$tmp"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#include <errno.h>
#define BIT(n) (1U << (n))
#define THERMAL_TEMP_INVALID (-274000)
#define THERMAL_EVENT_UNSPECIFIED 0
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define PSY_EVENT_PROP_CHANGED 0
#define POWER_SUPPLY_PROP_CAPACITY 1
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define STATUS 8
#define IRQ_HANDLED 1
typedef int irqreturn_t;
struct regmap { unsigned status; int error; };
struct thermal_zone_device { void *data; int updates; };
struct power_supply_desc { const char *name; };
struct power_supply { struct power_supply_desc *desc; };
union power_supply_propval { int intval; };
struct notifier_block { int id; };
static struct power_supply_desc desc = {"qcom-battmgr-bat"};
static struct power_supply bat = {&desc};
static int refs, registered, error, percent;
static struct power_supply *power_supply_get_by_name(const char *name)
{
	assert(!strcmp(name, "qcom-battmgr-bat"));
	if (!registered)
		return NULL;
	refs++;
	return &bat;
}
static int power_supply_get_property(struct power_supply *p, int id,
				     union power_supply_propval *out)
{
	assert(p == &bat && refs == 1 && id == POWER_SUPPLY_PROP_CAPACITY);
	out->intval = percent;
	return error;
}
static void power_supply_put(struct power_supply *p)
{
	assert(p == &bat && refs == 1);
	refs--;
}
static int regmap_read(struct regmap *map, unsigned addr, unsigned *out)
{
	assert(addr == 0x4708);
	*out = map->status;
	return map->error;
}
static void thermal_zone_device_update(struct thermal_zone_device *z, int event)
{
	assert(event == THERMAL_EVENT_UNSPECIFIED);
	z->updates++;
}
#define thermal_zone_device_priv(z) ((z)->data)
C
sed -n '/^struct uke_socd {/,/^};/p; /^struct uke_bcl_level {/,/^};/p;
 /^static int uke_socd_value(/,/^}/p; /^static int uke_socd_read(/,/^}/p;
 /^static int uke_socd_changed(/,/^}/p; /^static int uke_bcl_level_value(/,/^}/p;
 /^static int uke_bcl_level_read(/,/^}/p; /^static irqreturn_t uke_bcl_level_irq(/,/^}/p' "$driver"
cat <<'C'
int main(void)
{
	struct thermal_zone_device z = {};
	struct uke_socd soc = { .zone = &z };
	struct regmap map = {};
	struct uke_bcl_level level = { .map = &map, .zone = &z };
	int v = 0;

	assert(!uke_socd_read(&z, &v) && v == THERMAL_TEMP_INVALID);
	registered = 1;
	for (percent = -1; percent <= 101; percent++) {
		error = 0;
		assert(!uke_socd_read(&z, &v) && !refs);
		assert(v == (percent < 0 || percent > 100 ? THERMAL_TEMP_INVALID : 100 - percent));
		error = -ETIMEDOUT;
		assert(!uke_socd_read(&z, &v) && v == THERMAL_TEMP_INVALID && !refs);
	}
	assert(uke_socd_changed(&soc.nb, 1, &bat) == NOTIFY_DONE);
	desc.name = "qcom-battmgr-usb";
	assert(uke_socd_changed(&soc.nb, PSY_EVENT_PROP_CHANGED, &bat) == NOTIFY_DONE);
	assert(!z.updates);
	desc.name = "qcom-battmgr-bat";
	assert(uke_socd_changed(&soc.nb, PSY_EVENT_PROP_CHANGED, &bat) == NOTIFY_OK);
	assert(z.updates == 1);
	z.data = &level;
	for (level.index = 0; level.index < 3; level.index++) {
		for (map.status = 0; map.status < 256; map.status++) {
			assert(!uke_bcl_level_read(&z, &v));
			if ((map.status >> level.index) & 1)
				assert(v >= 1);
			else
				assert(v < 1 - 1);
		}
		map.error = -EIO;
		v = 99;
		assert(uke_bcl_level_read(&z, &v) == -EIO && v == 99);
		map.error = 0;
		assert(uke_bcl_level_irq(0, &level) == IRQ_HANDLED);
	}
	assert(z.updates == 4);
}
C
} >"$tmp/checks.c"
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Wno-unused-parameter -Werror -O2 -fsanitize=undefined \
        -fno-sanitize-recover=all -c "$tmp/checks.c" -o "$tmp/checks.o"
    gcc -fsanitize=undefined "$tmp/checks.o" -o "$tmp/checks"
    "$tmp/checks"
    echo "$cc: BCL-SOC capacity, notifier, errors, 768 alarm states and IRQ routing passed"
done
