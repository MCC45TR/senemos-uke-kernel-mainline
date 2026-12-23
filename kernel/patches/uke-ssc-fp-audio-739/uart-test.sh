#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual suspend callback against serial_core IRQ nesting.
set -euo pipefail
src=$1/drivers/tty/serial/qcom_geni_serial.c
grep -Fq 'bt = of_get_compatible_child(pdev->dev.of_node, "xiaomi,uke-wcn6750-bt");' "$src"
grep -Fq 'port->uke_bt = !!bt;' "$src"
grep -Fq 'dev_pm_set_dedicated_wake_irq_reverse(' "$src"
d=$(mktemp -d)
trap 'rm -f "$d"/{test.c,test.o,test}; rmdir "$d"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
struct qcom_geni_private_data { int drv; };
struct uart_port { struct qcom_geni_private_data *private_data; int irq; };
struct qcom_geni_serial_port { struct uart_port uport; int se; bool uke_bt; };
struct device { struct qcom_geni_serial_port *port; };
#define dev_get_drvdata(d) ((d)->port)
#define uart_console(u) (console)
#define QCOM_ICC_TAG_ACTIVE_ONLY 1
#define geni_icc_set_tag(s,t) ((void)0)
#define geni_icc_set_bw(s) ((void)0)
static bool console, console_suspend_enabled, open_port, tty_wake, guard;
static int depth, core_rc, force_rc, calls, masks, restores;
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
        /* An asserted level between suspended=1 and shutdown must be masked. */
        assert(depth == !open_port + guard);
        if (!core_rc && open_port && !tty_wake && (!console || console_suspend_enabled))
                ++depth; /* shutdown */
        return core_rc;
}
static inline __attribute__((unused)) int uart_resume_port(int drv, struct uart_port *u)
{
        assert(drv == 1 && u->irq == 17);
        ++restores;
        if (open_port && !tty_wake)
                --depth; /* startup */
        return 0;
}
static int pm_runtime_force_suspend(struct device *dev)
{
        assert(dev->port->uport.irq == 17);
        ++calls;
        return force_rc;
}
C
sed -n '/^static int qcom_geni_serial_suspend(/,/^}/p' "$src"
cat <<'C'
int main(void)
{
        struct qcom_geni_private_data data = { .drv = 1 };
        struct qcom_geni_serial_port port = { .uport = { &data, 17 } };
        struct device dev = { &port };
        for (unsigned x = 0; x < 128; x++) {
                port.uke_bt = x & 1;
                console = x & 2;
                console_suspend_enabled = x & 4;
                open_port = x & 8;
                tty_wake = x & 16;
                core_rc = x & 32 ? -16 : 0;
                force_rc = x & 64 ? -5 : 0;
                guard = port.uke_bt && !console;
                depth = !open_port;
                calls = masks = restores = 0;
                bool force = !core_rc && (!console || console_suspend_enabled);
                int rc = qcom_geni_serial_suspend(&dev);
                assert(rc == (core_rc ? core_rc : force ? force_rc : 0));
                assert(calls == force && masks == guard);
                assert(restores == (guard && force && force_rc));
                assert(depth == (!open_port || (force && !tty_wake && !restores)));
                if (force && !force_rc && open_port && !tty_wake)
                        --depth; /* ordinary startup */
                if (!rc || guard)
                        assert(depth == !open_port);
        }
        puts("GENI serial suspend IRQ nesting passed (128 cases)");
}
C
} >"$d/test.c"
for cc in gcc clang; do
    "$cc" -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -c "$d/test.c" -o "$d/test.o"
    gcc -fsanitize=undefined "$d/test.o" -o "$d/test"
    "$d/test"
done
