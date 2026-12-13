#!/usr/bin/env bash
# Compile the real read paths on COPR without a live PPM or power supply.
set -Eeuo pipefail
[[ $# == 1 && $(uname -m) == aarch64 ]]
source_file=$1/drivers/usb/typec/ucsi/psy.c
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

typedef uint32_t u32;
typedef unsigned long long u64;
#define PDO_MAX_OBJECTS 7
#define PDO_TYPE_FIXED 0
#define TYPEC_SINK 0
#define UCSI_TYPEC_VSAFE5V 5000
#define UCSI_TYPEC_DEFAULT_CURRENT 150
#define UCSI_TYPEC_1_5_CURRENT 1500
#define UCSI_TYPEC_3_0_CURRENT 3000
enum {
    UCSI_CONSTAT_PWR_OPMODE_DEFAULT, UCSI_CONSTAT_PWR_OPMODE_BC,
    UCSI_CONSTAT_PWR_OPMODE_PD, UCSI_CONSTAT_PWR_OPMODE_TYPEC1_5,
    UCSI_CONSTAT_PWR_OPMODE_TYPEC3_0,
};
enum power_supply_property {
    POWER_SUPPLY_PROP_CHARGE_TYPE, POWER_SUPPLY_PROP_USB_TYPE,
    POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_VOLTAGE_MIN,
    POWER_SUPPLY_PROP_VOLTAGE_MAX, POWER_SUPPLY_PROP_VOLTAGE_NOW,
    POWER_SUPPLY_PROP_CURRENT_MAX, POWER_SUPPLY_PROP_CURRENT_NOW,
    POWER_SUPPLY_PROP_SCOPE, POWER_SUPPLY_PROP_STATUS,
};
union power_supply_propval { int intval; };
struct ucsi;
struct ucsi_operations { bool (*contract_online)(struct ucsi *); };
struct ucsi { const struct ucsi_operations *ops; bool online; };
struct ucsi_connector {
    bool lock, partner, uke_pd_contract_enabled;
    u64 contract_status_ns, contract_pdos_ns, contract_status_seq, contract_pdos_seq;
    int64_t contract_boot_offset;
    int num_pdos;
    u32 rdo, src_pdos[PDO_MAX_OBJECTS];
    u32 status_CONNECTED, status_PWR_DIR, status_PWR_OPMODE, status_RDO;
    struct ucsi *ucsi;
};
struct power_supply { struct ucsi_connector *con; };
struct device { struct power_supply *psy; };
struct device_attribute { int unused; };
#define UCSI_CONSTAT(con, field) ((con)->status_##field)
#define lockdep_assert_held(held) assert(*(held))
#define TK_OFFS_BOOT 1
#define ktime_to_ns(value) (value)
#define ktime_mono_to_any(time, offset) ((int64_t)((time) + (offset)))
#define sysfs_emit sprintf
static u32 rdo_index(u32 rdo) { return (rdo >> 28) & 7; }
static u32 rdo_op_current(u32 rdo) { return ((rdo >> 10) & 1023) * 10; }
static u32 pdo_type(u32 pdo) { return pdo >> 30; }
static u32 pdo_max_current(u32 pdo) { return (pdo & 1023) * 10; }
static u32 pdo_fixed_voltage(u32 pdo) { return ((pdo >> 10) & 1023) * 50; }
static bool mutex_trylock(bool *held) { if (*held) return false; *held = true; return true; }
static void mutex_unlock(bool *held) { assert(*held); *held = false; }
static struct ucsi_connector *power_supply_get_drvdata(struct power_supply *psy) { return psy->con; }
static struct power_supply *dev_get_drvdata(struct device *dev) { return dev->psy; }
#define OTHER_GETTER(name) \
    static int ucsi_psy_get_##name(struct ucsi_connector *con, union power_supply_propval *val) \
    { assert(con); val->intval = 123; return 0; }
OTHER_GETTER(charge_type)
OTHER_GETTER(usb_type)
OTHER_GETTER(online)
OTHER_GETTER(voltage_min)
OTHER_GETTER(voltage_max)
OTHER_GETTER(current_max)
OTHER_GETTER(scope)
OTHER_GETTER(status)
C

for function in ucsi_psy_get_voltage_now ucsi_psy_get_current_now \
    ucsi_uke_selected_source_pdo ucsi_uke_psy_get_now ucsi_psy_get_prop uke_pd_contract_show; do
    awk -v fn="$function" '
        $0 ~ "^static [^ ]+ " fn "\\(" { found++; emit=1 }
        emit { print } emit && /^}/ { emit=0 }
        END { exit found!=1 || emit }
    ' "$source_file" >> "$work/check.c"
done

cat >> "$work/check.c" <<'C'
static bool contract_online(struct ucsi *ucsi) { return ucsi->online; }
static void expect_now(struct ucsi_connector *con, int ret, int ua, int uv)
{
    struct power_supply psy = { con };
    union power_supply_propval current = { .intval = -123 }, voltage = current;
    bool held = con->lock;

    assert(ucsi_psy_get_prop(&psy, POWER_SUPPLY_PROP_CURRENT_NOW, &current) == ret);
    assert(ucsi_psy_get_prop(&psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &voltage) == ret);
    assert(current.intval == ua && voltage.intval == uv && con->lock == held);
}

int main(void)
{
    const struct ucsi_operations ops = { .contract_online = contract_online };
    struct ucsi ucsi = { .ops = &ops, .online = true };
    const u32 fixed_45w = (300U << 10) | 300;
    const u32 request_45w = (1U << 28) | (300U << 10) | 300;
    const struct ucsi_connector base = {
        .partner = true, .uke_pd_contract_enabled = true, .ucsi = &ucsi,
        .contract_status_ns = 100, .contract_pdos_ns = 101, .contract_boot_offset = 1,
        .contract_status_seq = 2, .contract_pdos_seq = 2, .num_pdos = 1,
        .src_pdos = { fixed_45w }, .rdo = request_45w, .status_RDO = request_45w,
        .status_CONNECTED = 1, .status_PWR_OPMODE = UCSI_CONSTAT_PWR_OPMODE_PD,
        .status_PWR_DIR = TYPEC_SINK,
    };
    struct ucsi_connector con = base;
    expect_now(&con, 0, 3000000, 15000000);

#define REJECT(field, value) \
    do { con = base; con.field = (value); expect_now(&con, -ENODATA, -123, -123); } while (0)
    REJECT(num_pdos, 0);
    REJECT(num_pdos, 8);
    REJECT(contract_status_ns, 0);
    REJECT(contract_pdos_ns, 99);
    REJECT(contract_pdos_seq, 1);
    REJECT(contract_boot_offset, 2);
    REJECT(partner, false);
    REJECT(status_CONNECTED, 0);
    REJECT(status_PWR_DIR, 1);
    REJECT(status_RDO, 0);
    REJECT(src_pdos[0], 0);
    REJECT(src_pdos[0], (300U << 10) | 299);
    REJECT(src_pdos[0], 300);
    REJECT(src_pdos[0], fixed_45w | (3U << 30));
    REJECT(lock, true);
#undef REJECT

    con = base;
    ucsi.online = false;
    expect_now(&con, -ENODATA, -123, -123);
    ucsi.online = true;
    con.rdo = con.status_RDO = (2U << 28) | (300U << 10);
    expect_now(&con, -ENODATA, -123, -123);
    con.rdo = con.status_RDO = (1U << 28);
    expect_now(&con, -ENODATA, -123, -123);

    con = base;
    con.status_PWR_OPMODE = UCSI_CONSTAT_PWR_OPMODE_TYPEC1_5;
    expect_now(&con, 0, 1500000, 5000000);
    con = base;
    con.uke_pd_contract_enabled = false;
    con.num_pdos = 0;
    con.src_pdos[0] = 0;
    expect_now(&con, 0, 3000000, 0);

    con = base;
    con.src_pdos[0] |= (3U << 30);
    struct power_supply psy = { &con };
    struct device dev = { &psy };
    char buffer[128];
    unsigned version, valid, rdo, pdo, index;
    int count;
    u64 status, received_status, received_pdo;
    assert(uke_pd_contract_show(&dev, NULL, buffer) > 0);
    assert(sscanf(buffer, "%u %llu %llu %llu %u %u %u %u %d", &version, &status,
        &received_status, &received_pdo, &valid, &rdo, &pdo, &index, &count) == 9);
    assert(version == 1 && status == 2 && received_status == 100 && received_pdo == 101);
    assert(valid == 1 && rdo == request_45w && pdo == con.src_pdos[0] && index == 1 && count == 1);
    puts("Uke current and voltage require coherent fixed PD; raw contract and generic paths retained");
}
C

flags=(-std=c11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -UNDEBUG)
if [[ ${SANITIZE:-0} == 1 ]]; then flags+=(-fsanitize=undefined -fno-sanitize-recover=all); fi
"${CC:-gcc}" "${flags[@]}" "$work/check.c" -o "$work/check"
readelf -h "$work/check" | grep -F AArch64
"$work/check"
