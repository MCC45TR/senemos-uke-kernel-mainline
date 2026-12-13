#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Adapted from the Gunyah probe fixture in Uke kernel commit 2b8151de3.
set -Eeuo pipefail
driver=${1:?Gunyah driver source}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

sed -n '/^static bool gunyah_wdt_trial_pending(/,/^}/p;
        /^static bool gunyah_wdt_trial_expired(/,/^}/p;
        /^static unsigned int gunyah_wdt_hardware_timeout(/,/^}/p;
        /^static int gunyah_wdt_enable(/,/^}/p;
        /^static int gunyah_wdt_disable(/,/^}/p;
        /^static int gunyah_wdt_stop(/,/^}/p;
        /^static int gunyah_wdt_ping(/,/^}/p;
        /^static int gunyah_wdt_set_timeout(/,/^}/p;
        /^static int gunyah_wdt_probe(/,/^}/p' "$driver" > "$work/driver.inc"

cat > "$work/test.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define GFP_KERNEL 0
#define GUNYAH_WDT_STATUS 1
#define GUNYAH_WDT_PING 2
#define GUNYAH_WDT_CONTROL 3
#define GUNYAH_WDT_SET_TIME 4
#define WDT_CTRL_ENABLE 3
#define WDT_CTRL_DISABLE 2
#define GUNYAH_WDT_MAX_TIMEOUT_MS 32000U
#define WDOG_HW_RUNNING 0
#define READ_ONCE(value) (value)
#define WRITE_ONCE(value, next) ((value) = (next))
#define min(a, b) ((a) < (b) ? (a) : (b))
struct device { int unused; };
struct watchdog_device {
    const void *info, *ops;
    struct device *parent;
    unsigned int max_hw_heartbeat_ms, min_timeout, timeout;
    unsigned long status;
};
struct platform_device { struct device dev; void *data; };
struct uts { const char *release; };
static struct uts uts = { "7.3.6-test" };
static struct uts *init_utsname(void) { return &uts; }

static const char *boot_trial;
static bool boot_trial_retired, cross_deadline, active;
static long boot_trial_deadline, now;
static long ktime_get_boottime_seconds(void) { return now; }
static int start_error, stop_error, register_error;
static int starts, stops, restarts, registrations, pings;
static int armed_markers, stopped_markers, retired_markers;
static const int gunyah_wdt_info = 1, gunyah_wdt_ops = 2;
static struct watchdog_device object;

static int gunyah_wdt_call(int command, int a, int b)
{
    if (command == GUNYAH_WDT_SET_TIME) {
        assert(a == b && a >= 30000 && a <= 32000);
        return 0;
    }
    if (command == GUNYAH_WDT_CONTROL) {
        assert(!b);
        if (a == WDT_CTRL_ENABLE) {
            ++restarts;
            return 0;
        }
        assert(a == WDT_CTRL_DISABLE);
        ++stops;
        if (cross_deadline)
            now = boot_trial_deadline;
        return stop_error;
    }
    assert(!a && !b);
    if (command == GUNYAH_WDT_STATUS)
        return 0;
    assert(command == GUNYAH_WDT_PING);
    ++pings;
    return 0;
}

static int dev_err_probe(struct device *device, int error, const char *message)
{
    assert(device && message);
    return error;
}

#define dev_err(device, ...) assert(device)
static void check_info(struct device *device, const char *message)
{
    assert(device);
    if (!strcmp(message, "UKE ordinary boot: 7.3.6-test trial-watchdog-stopped\n")) {
        ++stopped_markers;
        return;
    }
    if (!strcmp(message,
        "UKE boot trial: 25fe6520-5c76-4ee4-8695-aed198b8fa99 7.3.6-test _b watchdog-retired\n")) {
        ++retired_markers;
        return;
    }
    assert(!strcmp(message,
        "UKE boot trial: 25fe6520-5c76-4ee4-8695-aed198b8fa99 7.3.6-test _b watchdog-armed\n"));
    ++armed_markers;
}

#define dev_info(device, format, ...) do { \
    char message[128]; \
    int length = snprintf(message, sizeof(message), format, __VA_ARGS__); \
    assert(length > 0 && (size_t)length < sizeof(message)); \
    check_info(device, message); \
} while (0)

static void *devm_kzalloc(struct device *device, size_t size, int flags)
{
    assert(device && size == sizeof(object) && !flags);
    memset(&object, 0, sizeof(object));
    return &object;
}

static int gunyah_wdt_start(struct watchdog_device *wdt)
{
    assert(wdt == &object && wdt->timeout == 32 && now < boot_trial_deadline);
    ++starts;
    return start_error;
}

static bool watchdog_active(struct watchdog_device *wdt)
{
    assert(wdt == &object);
    return active;
}

static void set_bit(int bit, unsigned long *value) { *value |= 1UL << bit; }
static void platform_set_drvdata(struct platform_device *device, void *data) { device->data = data; }
static void watchdog_set_restart_priority(struct watchdog_device *wdt, int priority)
{
    assert(wdt == &object && !priority);
}
static void watchdog_stop_ping_on_suspend(struct watchdog_device *wdt) { assert(wdt == &object); }

static int devm_watchdog_register_device(struct device *device, struct watchdog_device *wdt)
{
    assert(device == wdt->parent);
    ++registrations;
    assert((boot_trial && !boot_trial_retired) == !!(wdt->status & (1UL << WDOG_HW_RUNNING)));
    return register_error;
}

#include "driver.inc"

static void reset(const char *trial)
{
    memset(&object, 0, sizeof(object));
    boot_trial = trial;
    boot_trial_retired = cross_deadline = active = false;
    boot_trial_deadline = 0;
    now = 7;
    start_error = stop_error = register_error = 0;
    starts = stops = restarts = registrations = pings = 0;
    armed_markers = stopped_markers = retired_markers = 0;
}

int main(void)
{
    struct platform_device device = {0};
    const char *trial = "b/25fe6520-5c76-4ee4-8695-aed198b8fa99";

    reset(NULL);
    assert(!gunyah_wdt_probe(&device) && !starts && stops == 1 && registrations == 1);
    assert(!armed_markers && stopped_markers == 1);
    now = 500;
    assert(!gunyah_wdt_ping(&object) && pings == 1);

    reset(NULL);
    stop_error = -EIO;
    assert(!gunyah_wdt_probe(&device) && stops == 1 && registrations == 1);
    assert(!armed_markers && !stopped_markers);

    reset(NULL);
    register_error = -ENOMEM;
    assert(gunyah_wdt_probe(&device) == -ENOMEM && stops == 1 && registrations == 1);
    assert(!armed_markers && !stopped_markers);

    reset(trial);
    assert(!gunyah_wdt_probe(&device) && starts == 1 && !stops && registrations == 1);
    assert(armed_markers == 1 && !stopped_markers);
    assert(object.timeout == 32 && boot_trial_deadline == 187);
    now = 186;
    assert(!gunyah_wdt_ping(&object) && pings == 1);
    now = 187;
    assert(gunyah_wdt_ping(&object) == -ETIME && pings == 1);

    reset(trial);
    assert(!gunyah_wdt_probe(&device));
    now = 186;
    active = cross_deadline = true;
    assert(!gunyah_wdt_set_timeout(&object, 31) && object.timeout == 31);
    assert(stops == 1 && restarts == 1 && !retired_markers);
    assert(gunyah_wdt_trial_expired() && gunyah_wdt_ping(&object) == -ETIME);
    cross_deadline = false;
    stop_error = -EIO;
    assert(gunyah_wdt_stop(&object) == -EIO && gunyah_wdt_trial_pending() && !retired_markers);
    stop_error = 0;
    assert(!gunyah_wdt_stop(&object) && !gunyah_wdt_trial_pending() && retired_markers == 1);
    now = 500;
    assert(!gunyah_wdt_trial_expired() && !gunyah_wdt_ping(&object));
    assert(!gunyah_wdt_stop(&object) && retired_markers == 1);
    assert(!gunyah_wdt_probe(&device) && starts == 1 && registrations == 2);
    assert(armed_markers == 1 && !stopped_markers && retired_markers == 1);

    reset("b/");
    assert(gunyah_wdt_probe(&device) == -EINVAL && !starts && !stops && !registrations);
    assert(!armed_markers && !stopped_markers);
    reset(trial);
    start_error = -EIO;
    assert(gunyah_wdt_probe(&device) == -EIO && starts == 1 && !registrations);
    assert(!armed_markers && !stopped_markers);
    reset(trial);
    register_error = -ENOMEM;
    assert(gunyah_wdt_probe(&device) == -ENOMEM && starts == 1 && stops == 1 && registrations == 1);
    assert(!armed_markers && !stopped_markers);
}
C
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/test.c" -o "$work/test"
"$work/test"
