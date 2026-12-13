#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

source_file=${1:?Supply the prepared dp_display.c}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
#define DP_FEC_CONFIGURATION 0x120
#define DP_FEC_ERROR_COUNT_LSB 0x281
#define DP_FEC_READY 1
#define DP_FEC_ERR_COUNT_SEL_MASK (7 << 1)
#define DP_FEC_CORR_BLK_ERROR_COUNT (2 << 1)
#define DP_FEC_BIT_ERROR_COUNT (3 << 1)
#define DP_FEC_CORR_BLK_ERROR_COUNT_CAP (1 << 2)
#define DP_FEC_BIT_ERROR_COUNT_CAP (1 << 3)
#define DP_FEC_LANE_SELECT_MASK (3 << 4)
#define DP_FEC_LANE_1_SELECT (1 << 4)
#define DP_FEC_ERR_COUNT_VALID (1 << 7)
#define DP_FEC_ERROR_COUNT_MASK 0x7f
#define guard(lock) (void)
#define smp_load_acquire(ptr) (*(ptr))

struct drm_dp_aux {
    u8 config;
    bool valid;
    int fail_read, miscompare_write, fail_write, writes, samples;
};
struct msm_dp_display_private {
    bool dsc_control_bound, plugged;
    unsigned int plugged_lock;
    struct { bool mst_active; unsigned int active_stream_cnt; } msm_dp_display;
    struct { u8 fec_cap; bool dsc_active; } *panel;
    struct { struct { unsigned int num_lanes; } link_params; } *link;
    struct drm_dp_aux *aux;
};
struct device { struct msm_dp_display_private *dp; };
struct device_attribute { int type; };
#define dev_get_dp_display_private(dev) ((dev)->dp)

static int drm_dp_dpcd_write_byte(struct drm_dp_aux *aux, int addr, u8 val)
{
    assert(addr == DP_FEC_CONFIGURATION);
    assert(val & DP_FEC_READY);
    assert(val & DP_FEC_ERR_COUNT_SEL_MASK);
    ++aux->writes;
    if (aux->writes == aux->fail_write)
        return -ETIMEDOUT;
    aux->config = val;
    return 0;
}

static int drm_dp_dpcd_read_byte(struct drm_dp_aux *aux, int addr, u8 *val)
{
    assert(addr == DP_FEC_CONFIGURATION);
    *val = aux->config;
    if (aux->miscompare_write && aux->writes == aux->miscompare_write)
        *val ^= DP_FEC_LANE_1_SELECT;
    return 0;
}

static int drm_dp_dpcd_read_data(struct drm_dp_aux *aux, int addr, u8 *value, size_t size)
{
    assert(addr == DP_FEC_ERROR_COUNT_LSB);
    assert(size == 2);
    ++aux->samples;
    if (aux->samples == aux->fail_read)
        return -ETIMEDOUT;
    value[0] = aux->config & (DP_FEC_LANE_SELECT_MASK | DP_FEC_ERR_COUNT_SEL_MASK);
    value[1] = aux->valid ? DP_FEC_ERR_COUNT_VALID | 1 : 0;
    return 0;
}

static int sysfs_emit_at(char *buf, int offset, const char *format, ...)
{
    va_list args;
    int len;
    va_start(args, format);
    len = vsnprintf(buf + offset, 4096 - offset, format, args);
    va_end(args);
    return len;
}
C

for function in msm_dp_fec_set_selector msm_dp_fec_sample_count uke_dp_fec_counters_show; do
    awk -v name="$function" '
        /^static / && index($0, " " name "(") { capture=1 }
        capture { print }
        capture && /^}/ { done=1; exit }
        END { if (!done) exit 1 }
    ' "$source_file" >> "$work/check.c"
done

cat >> "$work/check.c" <<'C'
int main(void)
{
    const u8 original = DP_FEC_READY | 2;
    struct drm_dp_aux aux = { .config = original, .valid = true };
    struct msm_dp_display_private dp = {
        .dsc_control_bound = true,
        .plugged = true,
        .msm_dp_display.active_stream_cnt = 1,
        .aux = &aux,
    };
    __typeof__(*dp.panel) panel = {
        .dsc_active = true,
        .fec_cap = DP_FEC_CORR_BLK_ERROR_COUNT_CAP | DP_FEC_BIT_ERROR_COUNT_CAP,
    };
    __typeof__(*dp.link) link = { .link_params.num_lanes = 2 };
    struct device dev = { .dp = &dp };
    char buffer[4096];
    dp.panel = &panel;
    dp.link = &link;

    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) > 0);
    assert(strcmp(buffer, "lane=0 corrected_blocks=260 corrected_bits=262\n"
                          "lane=1 corrected_blocks=276 corrected_bits=278\n") == 0);
    assert(aux.writes == 5 && aux.samples == 4 && aux.config == original);

    panel.dsc_active = false;
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ENODATA);
    panel.dsc_active = true;
    dp.msm_dp_display.mst_active = true;
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ENODATA);
    dp.msm_dp_display.mst_active = false;
    panel.fec_cap = 0;
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -EOPNOTSUPP);
    panel.fec_cap = DP_FEC_BIT_ERROR_COUNT_CAP;
    link.link_params.num_lanes = 3;
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ENODATA);
    link.link_params.num_lanes = 1;
    aux.config = DP_FEC_READY;
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ENODATA);
    assert(aux.writes == 5 && aux.samples == 4);

    aux = (struct drm_dp_aux) { .config = original };
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) > 0);
    assert(strcmp(buffer, "lane=0 corrected_blocks=-1 corrected_bits=-1\n") == 0);
    assert(aux.writes == 2 && aux.samples == 1 && aux.config == original);

    aux = (struct drm_dp_aux) { .config = original, .fail_read = 1 };
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ETIMEDOUT);
    assert(aux.writes == 2 && aux.config == original);

    aux = (struct drm_dp_aux) { .config = original, .miscompare_write = 1 };
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -EIO);
    assert(aux.writes == 2 && aux.config == original && aux.samples == 0);

    aux = (struct drm_dp_aux) { .config = original, .fail_write = 2 };
    assert(uke_dp_fec_counters_show(&dev, NULL, buffer) == -ETIMEDOUT);
    assert(aux.config != original);
    return 0;
}
C

"${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/check.c" -o "$work/check"
ulimit -c 0
"$work/check"
printf 'DP FEC per-lane selection, readback and restoration checks passed.\n'
