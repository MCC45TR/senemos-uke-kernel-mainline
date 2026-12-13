#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
panel=$1
data=$2
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT
cat > "$work/fixture.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BIT(n) (1U << (n))
#define ALIGN(n, a) (((n) + (a) - 1) & ~((a) - 1))
#define MIPI_DSI_DCS_LONG_WRITE 0x39
#define MIPI_DSI_MSG_USE_LPM 1
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
struct drm_display_mode {
    unsigned int clock, hdisplay, hsync_start, hsync_end, htotal;
    unsigned int vdisplay, vsync_start, vsync_end, vtotal, width_mm, height_mm;
};
C
sed -n '/^struct o82_command {/,/^#include "o82-data.h"/p' "$panel" | sed '$d' >> "$work/fixture.c"
cat "$data" >> "$work/fixture.c"
cat >> "$work/fixture.c" <<'C'
struct mipi_dsi_device { int unused; };
struct mipi_dsi_msg {
    unsigned int channel, type, flags;
    size_t tx_len;
    const void *tx_buf;
};
struct o82_panel {
    const struct o82_profile *profiles, *active;
    struct mipi_dsi_device *dsi[2];
    bool initial_120hz_only, oem_refresh_modes;
};
static const struct o82_profile *expected;
static unsigned int command, packets, chunks, bytes, settled;
static bool raw;
static int failure;
static void msleep(unsigned int delay)
{
    assert(delay == 120);
    settled += delay;
}
static int qcom_uke_dsi_on_batch(struct mipi_dsi_device *dsi,
                              const struct mipi_dsi_msg *msgs,
                              unsigned int count)
{
    unsigned int chunk_bytes = 0;

    (void)dsi;
    assert(count && count <= 31);
    for (unsigned int i = 0; i < count; i++) {
        if (raw && command == 100)
            command += 4;
        assert(command < expected->on_count);
        const struct o82_command *cmd = &expected->on[command++];
        assert(msgs[i].type == cmd->type && msgs[i].channel == cmd->channel);
        assert(msgs[i].flags == MIPI_DSI_MSG_USE_LPM && msgs[i].tx_len == cmd->len);
        assert(!memcmp(msgs[i].tx_buf, cmd->data, cmd->len));
        chunk_bytes += ALIGN(cmd->len + 4, 4);
        packets++;
    }
    assert(chunk_bytes <= 248);
    bytes += chunk_bytes;
    return (int)chunks++ == failure ? -EIO : 0;
}
C
sed -n '/^static bool o82_rgb888_omit_dsc(/,/^static int o82_power_off(/p' "$panel" |
    sed '$d' >> "$work/fixture.c"
cat >> "$work/fixture.c" <<'C'
static void run_profile(struct o82_panel *ctx, bool rgb888,
                       unsigned int packet_count, unsigned int chunk_count,
                       unsigned int payload_bytes)
{
    expected = ctx->active;
    raw = rgb888;
    for (failure = -1; failure < (int)chunk_count; failure++) {
        packets = command = chunks = bytes = settled = 0;
        assert(o82_on_batch(ctx, raw) == (failure < 0 ? 0 : -EIO));
        assert(chunks == (failure < 0 ? chunk_count : (unsigned int)failure + 1));
        if (failure < 0) {
            assert(command == expected->on_count && packets == packet_count);
            assert(bytes == payload_bytes && settled == 120);
        } else {
            assert(settled == (failure >= (int)chunk_count - 2 ? 120U : 0U));
        }
    }
}

int main(void)
{
    assert(ARRAY_SIZE(o82_modes) == 7 && o82_modes[3].mode.hdisplay == 3200);
    const struct o82_profile *suppliers[] = {
        o82_36_02_0a_profiles, o82_42_02_0b_profiles,
    };
    for (unsigned int supplier = 0; supplier < ARRAY_SIZE(suppliers); supplier++) {
        for (unsigned int group = 0; group < 3; group++) {
            struct o82_panel ctx = {
                .profiles = suppliers[supplier], .active = &suppliers[supplier][group],
                .oem_refresh_modes = true,
            };
            run_profile(&ctx, false, supplier ? 108 : 171,
                        supplier ? 8 : 10, supplier ? 884 : 1448);
            if (supplier && group == 0) {
                run_profile(&ctx, true, 104, 8, 836);
            } else {
                packets = chunks = 0;
                assert(o82_on_batch(&ctx, true) == -EINVAL && !chunks && !packets);
            }
        }
    }
}
C
"${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all "$work/fixture.c" -o "$work/fixture"
"$work/fixture"
printf 'O82 RGB888 cold init omitted only the four DSC writes; all stock variants and DMA error cases passed.\n'
