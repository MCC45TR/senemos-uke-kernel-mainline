#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]]
source=$(realpath -e -- "$1")
work=$(mktemp -d)
trap 'rm -f -- "$work/probe.c" "$work/probe"; rmdir -- "$work"' EXIT
{
    cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <string.h>

struct device { const void *of_node; };
struct amba_device { struct device dev; struct { unsigned long start; } res; };
struct device_driver { const char *name; };
static bool uke;
static bool uke_cpu_trace;
static bool of_machine_is_compatible(const char *compatible)
{
    assert(strcmp(compatible, "xiaomi,uke") == 0);
    return uke;
}
C
    awk '/^static bool uke_coresight_amba_match\(/ {p=1} p {print} p && /^}/ {found++; p=0} END {exit found!=1}' "$source/drivers/amba/bus.c"
    awk '/^bool coresight_uke_cpu_trace_blocked\(void\)/ {p=1} p {print} p && /^}/ {found++; p=0} END {exit found!=1}' "$source/drivers/hwtracing/coresight/coresight-core.c"
    cat <<'C'
int main(void)
{
    const unsigned long funnels[] = { 0x13810000, 0x10042000, 0x10045000, 0x10b04000 };
    const struct device_driver etm = { "coresight-etm4x" };
    const struct device_driver funnel = { "coresight-dynamic-funnel" };
    const struct device_driver tmc = { "coresight-tmc" };
    const struct device_driver unrelated = { "uart-pl011" };
    struct amba_device dev = { .dev = { .of_node = &dev }, .res = { .start = 0x10b05000 } };

    assert(!coresight_uke_cpu_trace_blocked());
    assert(uke_coresight_amba_match(&dev, &etm));
    assert(uke_coresight_amba_match(&dev, &funnel));
    uke = true;
    assert(coresight_uke_cpu_trace_blocked());
    uke_cpu_trace = true;
    assert(!coresight_uke_cpu_trace_blocked());
    assert(!uke_coresight_amba_match(&dev, &etm));
    assert(uke_coresight_amba_match(&dev, &tmc));
    assert(!uke_coresight_amba_match(&dev, &funnel));
    for (unsigned int i = 0; i < sizeof(funnels) / sizeof(*funnels); i++) {
        dev.res.start = funnels[i];
        assert(uke_coresight_amba_match(&dev, &funnel));
        assert(!uke_coresight_amba_match(&dev, &tmc));
    }
    dev.res.start = 0x10048000;
    assert(!uke_coresight_amba_match(&dev, &tmc));
    assert(!uke_coresight_amba_match(&dev, &funnel));
    dev.res.start = 0x10b05000;
    dev.dev.of_node = 0;
    assert(!uke_coresight_amba_match(&dev, &tmc));
    assert(uke_coresight_amba_match(&dev, &unrelated));
    return 0;
}
C
} > "$work/probe.c"
gcc -std=c17 -Wall -Wextra -Werror -O2 "$work/probe.c" -o "$work/probe"
"$work/probe"
printf '%s\n' 'CoreSight rejects default Uke activation and admits only the fitted CPU AMBA route.'
