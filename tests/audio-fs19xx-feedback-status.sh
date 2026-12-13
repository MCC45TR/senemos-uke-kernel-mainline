#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
src=${1:?Pass the prepared FS19xx codec source}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

awk '/^#define FS19XX_(REG_DIGSTAT|DIGSTAT_ADC_RUN|DIGSTAT_DAC_RUN|REG_I2SCTRL|I2SCTRL_DOE)[[:space:]]/ {print; ++n}
     END {if (n != 5) exit 1}' "$src" > "$tmp/registers.inc"
awk '/^static int fs19xx_feedback_status_info\(/ {keep=1; ++start}
     /^static const struct snd_kcontrol_new fs19xx_controls\[\]/ {keep=0; ++end}
     keep {print} END {if (start != 1 || end != 1) exit 1}' "$src" > "$tmp/control.inc"
awk '/\.name = "Feedback Converter Status",/ {keep=1; ++start}
     keep && /^[[:space:]]*\},/ {keep=0; ++end}
     keep {print} END {if (start != 1 || end != 1) exit 1}' "$src" > "$tmp/access"
grep -Fq 'SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE' "$tmp/access"
if grep -Eq '\.put[[:space:]]*=|SNDRV_CTL_ELEM_ACCESS_WRITE' "$tmp/access"; then
    exit 1
fi

cat > "$tmp/fixture.c" <<'EOF'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define BIT(n) (1U << (n))
#define SNDRV_CTL_ELEM_TYPE_BOOLEAN 1
#define CAP_SYS_RAWIO 17
#include "registers.inc"

struct fs19xx_priv {
    bool require_protection, stream_active, powered, unmuted;
    bool draining, suspended, removing;
    int lock;
    void *regmap;
};
struct snd_soc_component { struct fs19xx_priv *priv; };
struct snd_kcontrol { struct snd_soc_component *component; };
struct snd_ctl_elem_info { int type, count; struct { struct { long min, max; } integer; } value; };
struct snd_ctl_elem_value { struct { struct { long value[4]; } integer; } value; };

static struct fs19xx_priv amp;
static bool authorized;
static unsigned int read_count, fail_read, digital_status, interface_status;

static int *acquire(int *lock)
{
    assert(!*lock);
    *lock = 1;
    return lock;
}

static void release(int **lock)
{
    assert(**lock == 1);
    **lock = 0;
}

#define guard(type) fixture_guard_##type
#define fixture_guard_mutex(lock) int *held_lock __attribute__((cleanup(release))) = acquire(lock)

static bool capable_noaudit(int cap)
{
    assert(cap == CAP_SYS_RAWIO);
    return authorized;
}

static struct snd_soc_component *snd_kcontrol_chip(struct snd_kcontrol *ctl)
{
    return ctl->component;
}

static struct fs19xx_priv *snd_soc_component_get_drvdata(struct snd_soc_component *component)
{
    return component->priv;
}

static int regmap_read(void *map, unsigned int reg, unsigned int *value)
{
    assert(map == amp.regmap && amp.lock == 1);
    ++read_count;
    assert((read_count == 1 && reg == 0x06) || (read_count == 2 && reg == 0x17));
    if (read_count == fail_read)
        return -EIO;
    *value = read_count == 1 ? digital_status : interface_status;
    return 0;
}

#include "control.inc"

static void reset_amp(void)
{
    amp = (struct fs19xx_priv) {
        .require_protection = true, .stream_active = true,
        .powered = true, .unmuted = true, .regmap = &amp,
    };
    authorized = true;
    read_count = fail_read = 0;
}

static void check_values(const struct snd_ctl_elem_value *out, long known,
                         long adc, long dac, long data)
{
    const long expected[] = {known, adc, dac, data};

    assert(!memcmp(out->value.integer.value, expected, sizeof(expected)));
    assert(!amp.lock);
}

int main(void)
{
    struct snd_soc_component component = {.priv = &amp};
    struct snd_kcontrol ctl = {.component = &component};
    struct snd_ctl_elem_info info;
    struct snd_ctl_elem_value out;
    bool *const required[] = {&amp.require_protection, &amp.stream_active, &amp.powered, &amp.unmuted};
    bool *const disallowed[] = {&amp.draining, &amp.suspended, &amp.removing};

    assert(!fs19xx_feedback_status_info(&ctl, &info));
    assert(info.type == SNDRV_CTL_ELEM_TYPE_BOOLEAN && info.count == 4);
    assert(info.value.integer.min == 0 && info.value.integer.max == 1);
    reset_amp();
    authorized = false;
    memset(&out, 0xff, sizeof(out));
    assert(!fs19xx_feedback_status_get(&ctl, &out) && !read_count);
    check_values(&out, 0, 0, 0, 0);

    for (size_t i = 0; i < sizeof(required) / sizeof(*required); ++i) {
        reset_amp();
        *required[i] = false;
        assert(!fs19xx_feedback_status_get(&ctl, &out) && !read_count);
        check_values(&out, 0, 0, 0, 0);
    }
    for (size_t i = 0; i < sizeof(disallowed) / sizeof(*disallowed); ++i) {
        reset_amp();
        *disallowed[i] = true;
        assert(!fs19xx_feedback_status_get(&ctl, &out) && !read_count);
        check_values(&out, 0, 0, 0, 0);
    }
    for (unsigned int state = 0; state < 8; ++state) {
        reset_amp();
        digital_status = 0xfffcU | (state & 3);
        interface_status = 0xf7ffU | ((state & 4) << 9);
        assert(!fs19xx_feedback_status_get(&ctl, &out) && read_count == 2);
        check_values(&out, 1, !!(state & 1), !!(state & 2), !!(state & 4));
    }
    for (unsigned int fault = 1; fault <= 2; ++fault) {
        reset_amp();
        fail_read = fault;
        assert(fs19xx_feedback_status_get(&ctl, &out) == -EIO && read_count == fault);
        check_values(&out, 0, 0, 0, 0);
    }
    puts("FS19xx converter status: four flags, restricted and idle reads without bus access, two bus failures passed.");
}
EOF

args=(-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter)
if [[ ${SANITIZE:-0} == 1 ]]; then
    args+=(-fsanitize=address,undefined -fno-sanitize-recover=all)
fi
"${CC:-cc}" "${args[@]}" "$tmp/fixture.c" -o "$tmp/fixture"
"$tmp/fixture"
