#!/usr/bin/bash
# Run actual driver and watchdog-core functions with inert SMCCC calls in COPR.
set -Eeuo pipefail
kernel=$(realpath -- "${1:?prepared kernel}")
driver=$kernel/drivers/watchdog/gunyah_wdt.c
core=$kernel/drivers/watchdog/watchdog_dev.c
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

grep -Fxq '#define GUNYAH_WDT_MAX_TIMEOUT_MS 32000U' "$driver"
grep -Fq 'wdd->max_hw_heartbeat_ms = GUNYAH_WDT_MAX_TIMEOUT_MS' "$driver"
grep -Fq 'watchdog_stop_ping_on_suspend(wdd)' "$driver"
grep -F '#define GUNYAH_WDT_MAX_TIMEOUT_MS' "$driver" > "$work/driver.inc"
sed -n '/^static unsigned int gunyah_wdt_hardware_timeout(/,/^}/p;
        /^static int gunyah_wdt_enable(/,/^}/p;
        /^static int gunyah_wdt_start(/,/^}/p;
        /^static int gunyah_wdt_stop(/,/^}/p;
        /^static int gunyah_wdt_set_timeout(/,/^}/p;
        /^static unsigned int gunyah_wdt_get_timeleft(/,/^}/p;
        /^static int gunyah_wdt_suspend(/,/^}/p;
        /^static int gunyah_wdt_resume(/,/^}/p' "$driver" >> "$work/driver.inc"
sed -n '/^static inline bool watchdog_timeout_invalid(/,/^}/p' "$kernel/include/linux/watchdog.h" > "$work/core.inc"
sed -n '/^static inline bool watchdog_need_worker(/,/^}/p;
        /^static ktime_t watchdog_next_keepalive(/,/^}/p' "$core" >> "$work/core.inc"

cat > "$work/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>

#define min(a, b) ((a) < (b) ? (a) : (b))
#define min_not_zero(a, b) ((a) && (b) ? min(a, b) : (a) | (b))
#define dev_err(dev, ...) assert(dev)
enum { GUNYAH_WDT_CONTROL, GUNYAH_WDT_SET_TIME };
enum { WDT_CTRL_DISABLE = 2, WDT_CTRL_ENABLE = 3 };

typedef int64_t ktime_t;
struct watchdog_core_data { ktime_t last_keepalive, open_deadline; };
struct watchdog_device;
struct device { struct watchdog_device *watchdog; };
struct watchdog_device {
    struct device *parent;
    struct watchdog_core_data *wd_data;
    unsigned int timeout, min_timeout, max_timeout, max_hw_heartbeat_ms;
    bool active, running;
};
static ktime_t now_ms;
static int elapsed_seconds;
static bool armed, fail_program_once, fail_stop_once;
static unsigned int hardware_ms, disable_calls;

static ktime_t ktime_get(void) { return now_ms; }
static ktime_t ms_to_ktime(unsigned int ms) { return ms; }
static ktime_t ktime_add(ktime_t a, ktime_t b) { return a + b; }
static ktime_t ktime_sub(ktime_t a, ktime_t b) { return a - b; }
static bool ktime_before(ktime_t a, ktime_t b) { return a < b; }
static bool watchdog_active(const struct watchdog_device *wdd) { return wdd->active; }
static bool watchdog_hw_running(const struct watchdog_device *wdd) { return wdd->running; }
static struct watchdog_device *dev_get_drvdata(struct device *dev) { return dev->watchdog; }
static int gunyah_wdt_get_time_since_last_ping(void) { return elapsed_seconds; }

static int gunyah_wdt_call(unsigned long cmd, unsigned long a, unsigned long b)
{
    if (cmd == GUNYAH_WDT_SET_TIME) {
        assert(!armed && a == b && a >= 1000 && a <= 32000);
        if (fail_program_once) {
            fail_program_once = false;
            return -EIO;
        }
        hardware_ms = a;
        return 0;
    }

    assert(cmd == GUNYAH_WDT_CONTROL && b == 0);
    if (a == WDT_CTRL_DISABLE) {
        ++disable_calls;
        if (fail_stop_once) {
            fail_stop_once = false;
            return -EIO;
        }
        if (!armed)
            return -EINVAL;
        armed = false;
    } else {
        assert(a == WDT_CTRL_ENABLE && !armed && hardware_ms);
        armed = true;
    }
    return 0;
}

#include "core.inc"
#include "driver.inc"

int main(void)
{
    struct watchdog_core_data core = {0};
    struct device dev;
    struct watchdog_device wdd = {
        .parent = &dev, .wd_data = &core, .timeout = 32, .min_timeout = 1,
        .max_hw_heartbeat_ms = GUNYAH_WDT_MAX_TIMEOUT_MS,
    };
    dev.watchdog = &wdd;

    assert(watchdog_timeout_invalid(&wdd, 0));
    assert(watchdog_timeout_invalid(&wdd, UINT_MAX / 1000 + 1));
    assert(!watchdog_timeout_invalid(&wdd, 600));
    assert(!watchdog_need_worker(&wdd));
    assert(!gunyah_wdt_start(&wdd) && hardware_ms == 32000 && armed);
    wdd.active = true;
    assert(!watchdog_need_worker(&wdd));

    assert(!gunyah_wdt_set_timeout(&wdd, 600));
    assert(wdd.timeout == 600 && hardware_ms == 32000 && disable_calls == 1);
    assert(watchdog_need_worker(&wdd));
    assert(watchdog_next_keepalive(&wdd) == 16000);
    now_ms = 560000;
    assert(watchdog_next_keepalive(&wdd) == 8000);
    now_ms = 568000;
    assert(watchdog_next_keepalive(&wdd) == 0);

    assert(!gunyah_wdt_suspend(&dev) && !armed);
    assert(!gunyah_wdt_resume(&dev) && armed && disable_calls == 2 && hardware_ms == 32000);
    elapsed_seconds = 7;
    assert(gunyah_wdt_get_timeleft(&wdd) == 25);
    elapsed_seconds = -EIO;
    assert(gunyah_wdt_get_timeleft(&wdd) == 0);

    fail_stop_once = true;
    assert(gunyah_wdt_set_timeout(&wdd, 30) == -EIO && armed && wdd.timeout == 600);
    fail_program_once = true;
    assert(gunyah_wdt_set_timeout(&wdd, 30) == -EIO && armed && wdd.timeout == 600 && hardware_ms == 32000);
    assert(!gunyah_wdt_set_timeout(&wdd, 30) && armed && wdd.timeout == 30 && hardware_ms == 30000);
    assert(!watchdog_need_worker(&wdd));
    assert(!gunyah_wdt_set_timeout(&wdd, 1) && armed && wdd.timeout == 1 && hardware_ms == 1000);
    return 0;
}
C
# Match Kbuild's treatment of unused arguments on driver callbacks.
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter "$work/test.c" -o "$work/test"
"$work/test"
printf 'Actual Gunyah driver and watchdog-core timeout/worker boundaries pass with mocked hardware.\n'
