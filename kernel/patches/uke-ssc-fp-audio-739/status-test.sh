#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$1/drivers/power/supply
test "$(grep -Fc 'power_supply_refresh_status(battery);' "$src/qcom_battmgr.c")" = 1
sed -n '/^static void qcom_battmgr_uke_battery_status_worker(/,/^}/p' "$src/qcom_battmgr.c" |
    grep -Fq 'power_supply_refresh_status(battery);'
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define UEVENT_BUFFER_SIZE 2048
#define NSEC_PER_SEC 1000000000L
typedef uint64_t u64;
struct kobj_uevent_env { char buf[UEVENT_BUFFER_SIZE]; int buflen; };
struct device { int unused; };
struct power_supply {
    int changed_work;
    bool changed, refresh_only;
    struct power_supply_refresh *refresh;
};
static struct power_supply supply;
static int *worker, error;
static u64 now;
#define dev_to_psy(d) ((void)(d), &supply)
#define power_supply_uevent(d,e) (error)
#define ktime_get_boottime_ns() now
#define current_work() worker
#define dev_dbg(...) ((void)0)
#define spin_lock_irqsave(l,f) ((f)=1)
#define spin_unlock_irqrestore(l,f) assert(f)
#define pm_stay_awake(p) ((void)0)
#define schedule_work(w) ((void)0)
C
sed -n '/^struct power_supply_refresh {/,/^};/p; /^static bool power_supply_same_status(/,/^}/p; /^static int power_supply_class_uevent(/,/^}/p; /^static void power_supply_queue_change(/,/^}/p' "$src/power_supply_core.c"
cat <<'C'
int main(void)
{
    struct power_supply_refresh cache = {};
    struct kobj_uevent_env env = { "one\0two", 8 };
    for (int mask = 0; mask < 256; mask++) {
        supply.changed = false;
        for (int i = 0; i < 8; i++)
            power_supply_queue_change(&supply, mask & (1 << i));
        assert(supply.changed && supply.refresh_only == (mask == 255));
    }
    worker = &supply.changed_work;
    assert(!power_supply_class_uevent(NULL, &env));
    supply.refresh = &cache;
    assert(!power_supply_class_uevent(NULL, &env) && !cache.len);
    cache.comparing = true;
    assert(!power_supply_class_uevent(NULL, &env));
    for (int i = 1; i < 4; i++) {
        now += NSEC_PER_SEC / 2;
        assert(power_supply_class_uevent(NULL, &env) == -EALREADY);
    }
    now += NSEC_PER_SEC / 2;
    assert(!power_supply_class_uevent(NULL, &env));
    env.buf[6]++;
    assert(!power_supply_class_uevent(NULL, &env));
    env.buflen--;
    assert(!power_supply_class_uevent(NULL, &env));
    error = -ENODEV;
    assert(power_supply_class_uevent(NULL, &env) == error);
    error = 0;
    worker = NULL;
    assert(!power_supply_class_uevent(NULL, &env));
    worker = &supply.changed_work;
    env.buflen = UEVENT_BUFFER_SIZE + 1;
    assert(!power_supply_class_uevent(NULL, &env) && !cache.len);
    env.buflen = UEVENT_BUFFER_SIZE;
    assert(!power_supply_class_uevent(NULL, &env));
    assert(power_supply_class_uevent(NULL, &env) == -EALREADY);
    env.buf[UEVENT_BUFFER_SIZE-1]++;
    assert(!power_supply_class_uevent(NULL, &env));
    puts("Status refresh event comparison and change priority passed");
    return 0;
}
C
} >check.c
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done
