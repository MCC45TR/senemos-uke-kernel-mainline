#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$1/drivers
rear=$src/media/i2c/uke-rear-camera-power.h
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint16_t u16;
typedef uint32_t u32;
struct i2c_client { int unused; };
struct uke_rear_camera_power { int unused; };
static int reads, off, first, second, power_on, park, warnings;
#define dev_warn(...) ((void)++warnings)
#define uke_rear_camera_power_on(p) ((void)(p), power_on)
#define uke_rear_camera_power_off(p) ((void)(p), ++off, park)
C
sed -n '/^struct uke_rear_camera_sample {/,/^};/p' "$rear"
cat <<'C'
static void uke_rear_camera_read_ids(struct i2c_client *client,
                                     struct uke_rear_camera_sample *s)
{
    assert(!client && !s->model_id && !s->oem_id && !s->oem_result && !s->model_result);
    int code = reads++ ? second : first;
    s->oem_result = code == 1 ? 0 : code;
    s->model_result = code == 1 ? -ETIMEDOUT : code;
    s->oem_id = 0xd42;
    s->model_id = 0x560d42;
}
C
sed -n '/^static inline int uke_rear_camera_sample(/,/^}/p' "$rear"
cat <<'C'
struct cci { bool uke; int irq; };
struct device { struct cci *c; };
static int step, clock_error;
#define __maybe_unused
#define dev_get_drvdata(dev) ((dev)->c)
#define disable_irq(irq) assert((irq) == 3 && step++ == 0)
#define cci_disable_clocks(c) assert(step++ == 1)
#define cci_enable_clocks(c) (assert(step++ == 2), clock_error)
#define cci_init(c) assert(step++ == 3)
#define enable_irq(irq) assert((irq) == 3 && step++ == 4)
C
sed -n '/^static int __maybe_unused cci_.*_runtime(/,/^}/p' "$src/i2c/busses/i2c-qcom-cci.c"
cat <<'C'
static void run(int error, int retry, int expected)
{
    struct uke_rear_camera_sample s = {};
    first = error;
    second = retry;
    warnings = reads = off = 0;
    assert(uke_rear_camera_sample(NULL, NULL, &s) == (power_on ?: park));
    assert(off == !power_on && reads == expected && warnings == (expected == 2));
    if (reads)
        assert(s.model_result == (expected == 2 ? retry : error));
}
int main(void)
{
    struct cci c = { true, 3 };
    struct device d = { &c };
    run(0, 0, 1);
    run(-EIO, 0, 1);
    run(-ENXIO, 0, 1);
    run(-ENODEV, 0, 1);
    run(-ETIMEDOUT, 0, 2);
    run(1, 0, 2);
    run(-ETIMEDOUT, -ETIMEDOUT, 2);
    run(1, -EIO, 2);
    park = -EBUSY;
    run(-ETIMEDOUT, 0, 2);
    power_on = -EPERM;
    run(0, 0, 0);
    for (int i = 0; i < 10000; i++) {
        step = 0;
        assert(!cci_suspend_runtime(&d));
        clock_error = -EIO;
        assert(cci_resume_runtime(&d) == -EIO && step == 3);
        step = 2;
        clock_error = 0;
        assert(!cci_resume_runtime(&d) && step == 5);
    }
    c.uke = false;
    step = 1;
    assert(!cci_suspend_runtime(&d));
    assert(!cci_resume_runtime(&d) && step == 4);
    puts("Rear identity and CCI runtime PM ordering passed");
}
C
} >check.c
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done
