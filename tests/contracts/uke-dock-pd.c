/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;

#define TK_OFFS_BOOT 0
#define PDO_MAX_OBJECTS 7
#define PDO_TYPE_FIXED 0
#define TYPEC_SINK 0
#define UCSI_CONSTAT_PWR_OPMODE_PD 3
#define UCSI_CONSTAT(con, field) ((con)->field)
#define lockdep_assert_held(lock) assert(*(lock))
#define ktime_to_ns(value) (value)
#define ktime_mono_to_any(time, clock) (boot_offset + (time) + (clock))

static uint64_t boot_offset = 10;

enum power_supply_property {
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_VOLTAGE_MIN,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
};

union power_supply_propval {
	int intval;
};

struct ucsi;
struct ucsi_operations {
	bool (*contract_online)(struct ucsi *ucsi);
};

struct ucsi {
	const struct ucsi_operations *ops;
	bool available;
};

struct ucsi_connector {
	struct ucsi *ucsi;
	bool lock, partner, CONNECTED;
	int PWR_DIR, PWR_OPMODE, num_pdos;
	uint64_t contract_boot_offset, contract_pdos_ns, contract_status_ns;
	uint64_t contract_pdos_seq, contract_status_seq;
	u32 RDO, rdo, src_pdos[PDO_MAX_OBJECTS];
};

static bool contract_online(struct ucsi *ucsi)
{
	return ucsi->available;
}

static bool mutex_trylock(bool *lock)
{
	if (*lock)
		return false;
	*lock = true;
	return true;
}

static void mutex_unlock(bool *lock)
{
	assert(*lock);
	*lock = false;
}

static u32 rdo_index(u32 rdo) { return (rdo >> 28) & 7; }
static u32 rdo_op_current(u32 rdo) { return ((rdo >> 10) & 1023) * 10; }
static u32 pdo_type(u32 pdo) { return pdo >> 30; }
static u32 pdo_fixed_voltage(u32 pdo) { return ((pdo >> 10) & 1023) * 50; }
static u32 pdo_max_current(u32 pdo) { return (pdo & 1023) * 10; }

static int ucsi_psy_get_current_max(struct ucsi_connector *con, union power_supply_propval *val)
{
	val->intval = pdo_max_current(con->src_pdos[0]) * 1000;
	return 0;
}

static int ucsi_psy_get_voltage_min(struct ucsi_connector *con, union power_supply_propval *val)
{
	val->intval = pdo_fixed_voltage(con->src_pdos[0]) * 1000;
	return 0;
}

static int ucsi_psy_get_voltage_max(struct ucsi_connector *con, union power_supply_propval *val)
{
	val->intval = pdo_fixed_voltage(con->src_pdos[1]) * 1000;
	return 0;
}

static int ucsi_psy_get_current_now(struct ucsi_connector *con, union power_supply_propval *val)
{
	assert(con->PWR_OPMODE != UCSI_CONSTAT_PWR_OPMODE_PD);
	val->intval = 1500000;
	return 0;
}

static int ucsi_psy_get_voltage_now(struct ucsi_connector *con, union power_supply_propval *val)
{
	assert(con->PWR_OPMODE != UCSI_CONSTAT_PWR_OPMODE_PD);
	val->intval = 5000000;
	return 0;
}

#include "pd-kernel.inc"

static void expect_unavailable(struct ucsi_connector *con)
{
	union power_supply_propval val = { .intval = -1 };

	for (int prop = POWER_SUPPLY_PROP_CURRENT_MAX; prop <= POWER_SUPPLY_PROP_VOLTAGE_NOW; prop++)
		assert(ucsi_uke_psy_get_power(con, prop, &val) == -ENODATA && val.intval == -1);
}

int main(void)
{
	const struct ucsi_operations ops = { contract_online };
	struct ucsi ucsi = { &ops, true };
	struct ucsi_connector con = {
		.ucsi = &ucsi, .partner = true, .CONNECTED = true,
		.PWR_OPMODE = UCSI_CONSTAT_PWR_OPMODE_PD, .num_pdos = 2,
		.contract_boot_offset = boot_offset, .contract_status_ns = 20, .contract_pdos_ns = 21,
		.contract_status_seq = 3, .contract_pdos_seq = 3,
		.RDO = (2U << 28) | (180U << 10), .rdo = (2U << 28) | (180U << 10),
		.src_pdos = { (100U << 10) | 300U, (180U << 10) | 200U },
	};
	union power_supply_propval val;

	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_CURRENT_NOW, &val) == 0 &&
	       val.intval == 1800000);
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val) == 0 &&
	       val.intval == 9000000);
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_CURRENT_MAX, &val) == 0 &&
	       val.intval == 3000000);
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_VOLTAGE_MIN, &val) == 0 &&
	       val.intval == 5000000);

	con.num_pdos = 0;
	expect_unavailable(&con);
	con.num_pdos = 2;
	con.contract_pdos_seq--;
	expect_unavailable(&con);
	con.contract_pdos_seq++;
	boot_offset++;
	expect_unavailable(&con);
	boot_offset--;
	ucsi.available = false;
	expect_unavailable(&con);
	ucsi.available = true;
	con.lock = true;
	expect_unavailable(&con);
	con.lock = false;
	con.CONNECTED = false;
	expect_unavailable(&con);
	con.CONNECTED = true;
	con.rdo = 0;
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_CURRENT_NOW, &val) == -ENODATA);
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_VOLTAGE_MAX, &val) == 0 &&
	       val.intval == 9000000);
	con.PWR_OPMODE = 1;
	assert(ucsi_uke_psy_get_power(&con, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val) == 0 &&
	       val.intval == 5000000);

	puts("UCSI power properties passed fixed PDO, no PDO, stale status, resume, detach and Type-C fallback");
	return 0;
}
