#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual suspend and resume callbacks against serial_core IRQ nesting.
set -euo pipefail
src=$1/drivers/tty/serial/qcom_geni_serial.c
grep -Fq 'bt = of_get_compatible_child(pdev->dev.of_node, "xiaomi,uke-wcn6750-bt");' "$src"
grep -Fq 'port->uke_bt = qcom_geni_serial_uke_bt(pdev->dev.of_node,' "$src"
grep -Fq 'dev_pm_set_dedicated_wake_irq_reverse(' "$src"
d=$(mktemp -d)
trap 'rm -f "$d"/{test.c,test.o,test}; rmdir "$d"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
struct device_node { bool enabled, match; struct device_node *next; };
static bool device_uke, device_sm7675;
static int of_machine_is_compatible(const char *name)
{
        if (!strcmp(name, "xiaomi,uke"))
                return device_uke;
        assert(!strcmp(name, "qcom,sm7675"));
        return device_sm7675;
}
static int of_device_is_compatible(struct device_node *child, const char *name)
{
        assert(!strcmp(name, "xiaomi,uke-wcn6750-bt"));
        return child->match;
}
#define for_each_available_child_of_node_scoped(np, child) \
        for (struct device_node *child = (np); child; child = child->next) \
                if (child->enabled)
struct device;
struct tty_port { bool suspended, initialized; };
struct uart_state { struct tty_port port; };
struct qcom_geni_private_data { int drv; };
struct uart_port {
        struct qcom_geni_private_data *private_data;
        int irq;
        struct uart_state *state;
        struct device *dev;
};
struct geni_se { bool has_opp; };
struct ops {
        int (*power_on)(struct geni_se *);
        int (*power_off)(struct geni_se *);
};
struct qcom_geni_serial_port {
        struct uart_port uport;
        struct geni_se se;
        bool uke_bt;
        const struct ops *dev_data;
        unsigned long clk_rate;
};
struct device { struct qcom_geni_serial_port *port; };
#define dev_get_drvdata(d) ((d)->port)
#define uart_console(u) ((void)(u), console)
#define QCOM_ICC_TAG_ACTIVE_ONLY 1
#define QCOM_ICC_TAG_ALWAYS 0
#define geni_icc_set_tag(s,t) ((void)0)
#define geni_icc_set_bw(s) ((void)0)
#define dev_err(dev, ...) ((void)(dev))
#define tty_port_suspended(p) ((p)->suspended)
#define tty_port_initialized(p) ((p)->initialized)
#define __maybe_unused
static int on_rc, opp_rc, off_rc, powered, off_calls;
static int mock_on(struct geni_se *se)
{
        assert(se);
        powered = !on_rc;
        return on_rc;
}
static int mock_off(struct geni_se *se)
{
        assert(se && powered);
        ++off_calls;
        powered = 0;
        return off_rc;
}
static int dev_pm_opp_set_rate(struct device *dev, unsigned long rate)
{
        assert(rate == 42 && dev->port->se.has_opp);
        return opp_rc;
}
static bool console, console_suspend_enabled, open_port, tty_wake, guard;
static int depth, core_rc, force_rc, calls, masks, restores;
static int resume_rc, get_rc, startup_rc, refs, gets, puts_count, core_resume_rc;
static int mmio, force_resumes;
static inline __attribute__((unused)) int pm_runtime_resume_and_get(struct device *dev)
{
        assert(guard && dev->port->uport.state->port.suspended);
        ++gets;
        if (!get_rc)
                ++refs;
        return get_rc;
}
static inline __attribute__((unused)) int pm_runtime_put_sync(struct device *dev)
{
        assert(dev->port && refs > 0);
        --refs;
        ++puts_count;
        return 0;
}
static int pm_runtime_force_resume(struct device *dev)
{
        assert(dev->port);
        ++force_resumes;
        return resume_rc;
}
static int pm_runtime_resume(struct device *dev)
{
        assert(dev->port && console && console_suspend_enabled);
        return 0;
}
static inline __attribute__((unused)) void disable_irq(int irq)
{
        assert(irq == 17);
        ++masks;
        ++depth;
}
static inline __attribute__((unused)) void enable_irq(int irq)
{
        assert(irq == 17 && depth > 0);
        --depth;
}
static int uart_suspend_port(int drv, struct uart_port *u)
{
        assert(drv == 1 && u->irq == 17);
        assert(depth == !open_port + guard);
        if (!core_rc && open_port && !tty_wake && (!console || console_suspend_enabled)) {
                u->state->port.suspended = true;
                u->state->port.initialized = false;
                ++depth; /* shutdown */
                --refs;
        }
        return core_rc;
}
static int uart_resume_port(int drv, struct uart_port *u)
{
        assert(drv == 1 && u->irq == 17);
        ++restores;
        if (core_resume_rc)
                return core_resume_rc;
        if (u->state->port.suspended) {
                /* serial_core calls set_mctrl before the driver's startup. */
                assert(!guard || refs > 0);
                ++mmio;
                if (!startup_rc) {
                        ++refs;
                        --depth;
                        u->state->port.initialized = true;
                }
                u->state->port.suspended = false;
        }
        /* The core does not return a startup failure to the platform. */
        return 0;
}
static int pm_runtime_force_suspend(struct device *dev)
{
        assert(dev->port->uport.irq == 17);
        ++calls;
        return force_rc;
}
C
sed -n '/^static bool qcom_geni_serial_uke_bt(/,/^}/p' "$src"
sed -n '/^static int __maybe_unused qcom_geni_serial_runtime_resume(/,/^}/p' "$src"
sed -n -e '/^static int qcom_geni_serial_restore_port(/,/^}/p' \
       -e '/^static int qcom_geni_serial_suspend(/,/^}/p' \
       -e '/^static int qcom_geni_serial_resume(/,/^}/p' "$src"
cat <<'C'
int main(void)
{
        struct qcom_geni_private_data data = { .drv = 1 };
        struct uart_state state = { 0 };
        struct qcom_geni_serial_port port = { 0 };
        struct device dev = { &port };
        port.uport = (struct uart_port){ &data, 17, &state, &dev };
        for (unsigned x = 0; x < 128; x++) {
                device_uke = x & 1;
                device_sm7675 = x & 2;
                struct device_node b = { x & 4, x & 8, NULL };
                struct device_node a = { true, false, x & 16 ? &b : NULL };
                int irq = x & 32 ? 17 : 0;
                bool is_console = x & 64;
                bool match = device_uke && device_sm7675 && b.enabled &&
                        b.match && a.next && irq && !is_console;
                assert(qcom_geni_serial_uke_bt(&a, irq, is_console) == match);
                assert(!qcom_geni_serial_uke_bt(&a, -1, is_console));
        }
        puts("Uke Bluetooth UART match checks passed (128 cases)");
        for (unsigned x = 0; x < 2048; x++) {
                port.uke_bt = x & 1;
                console = x & 2;
                console_suspend_enabled = x & 4;
                open_port = x & 8;
                tty_wake = x & 16;
                core_rc = x & 32 ? -16 : 0;
                force_rc = x & 64 ? -5 : 0;
                resume_rc = x & 128 ? -22 : 0;
                get_rc = x & 256 ? -13 : 0;
                startup_rc = x & 512 ? -19 : 0;
                core_resume_rc = x & 1024 ? -11 : 0;
                guard = port.uke_bt && !console;
                state.port = (struct tty_port){ false, open_port };
                depth = !open_port;
                refs = open_port;
                calls = masks = restores = gets = puts_count = mmio = force_resumes = 0;
                bool force = !core_rc && (!console || console_suspend_enabled);
                bool stopped = force && open_port && !tty_wake;
                bool rollback = force && force_rc && guard;
                int rc = qcom_geni_serial_suspend(&dev);
                assert(rc == (core_rc ? core_rc : force ? force_rc : 0));
                assert(calls == force && masks == guard);
                if (!rc) {
                        rc = qcom_geni_serial_resume(&dev);
                        int expected = force && resume_rc ? resume_rc :
                                guard && stopped && get_rc ? get_rc :
                                core_resume_rc ? core_resume_rc :
                                guard && stopped && startup_rc ? -EIO : 0;
                        assert(rc == expected);
                }
                bool normal = !core_rc && (!force || (!force_rc && !resume_rc));
                bool restore = rollback || normal;
                bool power = restore && guard && stopped;
                bool core = restore && !(power && get_rc);
                bool start = core && stopped && !core_resume_rc;
                assert(force_resumes == (force && !force_rc));
                assert(gets == power && puts_count == (power && !get_rc));
                assert(restores == core && mmio == start);
                assert(refs == (open_port && (!stopped || (start && !startup_rc))));
                assert(depth == !refs);
        }
        for (unsigned x = 0; x < 256; x++) {
                struct ops ops = { x & 1 ? mock_on : NULL, x & 2 ? mock_off : NULL };
                port.dev_data = &ops;
                port.uke_bt = x & 4;
                port.se.has_opp = x & 8;
                port.clk_rate = x & 16 ? 42 : 0;
                on_rc = x & 32 ? -13 : 0;
                opp_rc = x & 64 ? -22 : 0;
                off_rc = x & 128 ? -16 : 0;
                off_calls = powered = 0;
                int rc = qcom_geni_serial_runtime_resume(&dev);
                bool failed = ops.power_on && on_rc;
                bool opp_failed = !failed && port.se.has_opp && port.clk_rate && opp_rc;
                assert(rc == (failed ? on_rc : opp_failed ? opp_rc : 0));
                assert(off_calls == (port.uke_bt && ops.power_on && ops.power_off && opp_failed));
        }
        puts("GENI serial runtime resume checks passed (256 cases)");
        puts("GENI serial suspend and resume IRQ and power checks passed (2048 cases)");
}
C
} >"$d/test.c"
for cc in gcc clang; do
    "$cc" -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -c "$d/test.c" -o "$d/test.o"
    gcc -fsanitize=undefined "$d/test.o" -o "$d/test"
    "$d/test"
done
