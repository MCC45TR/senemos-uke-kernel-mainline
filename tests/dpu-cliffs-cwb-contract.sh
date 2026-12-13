#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=${1:?Supply the prepared kernel source tree}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
dpu=$tree/drivers/gpu/drm/msm/disp/dpu1

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BIT(i) (1U << (i))
#define hweight32(v) __builtin_popcount(v)
#define ENAVAIL 119
#define PINGPONG_0 0
#define PINGPONG_CWB_0 4
#define DRM_MODE_ENCODER_VIRTUAL 1
#define DRM_MODE_ENCODER_DSI 2
#define DRM_MODE_ENCODER_TMDS 3
#define DRM_MODE_ENCODER_DPMST 4
#define WB_1 1
#define WB_2 2
#define INTF_DP 1
#define INTF_HDMI 2

struct dpu_hw_merge_3d { int id; };
struct dpu_hw_pingpong { struct dpu_hw_merge_3d *merge_3d; };
struct dpu_rm {
    struct dpu_hw_pingpong *pingpong_blks[8];
    const void *cwb_blks[4];
    const void *mixer_blks[4];
};
struct dpu_global_state {
    uint32_t pingpong_to_crtc_id[8];
    uint32_t cwb_to_crtc_id[4];
    uint32_t mixer_to_crtc_id[4];
};
struct msm_display_topology { int num_lm; };
#define to_dpu_hw_pingpong(hw) (hw)

struct dpu_mdss_cfg { int id; };
static const struct dpu_mdss_cfg dpu_sm7675_cfg = { .id = 1 };
static const struct dpu_mdss_cfg other = { .id = 2 };
struct dpu_kms { const struct dpu_mdss_cfg *catalog; };
struct msm_drm_private { struct dpu_kms *kms; };
struct drm_device { struct msm_drm_private *dev_private; };
struct drm_encoder { int encoder_type; struct drm_device *dev; };
struct dpu_encoder_virt {
    struct drm_encoder base;
    struct { int h_tile_instance[1]; int intf_type; } disp_info;
};
#define to_dpu_kms(kms) (kms)
#define to_dpu_encoder_virt(encoder) ((struct dpu_encoder_virt *)(encoder))
C

extract() {
    awk -v function_name="$2" '
        /^static / && index($0, " " function_name "(") { capture=1 }
        capture { print }
        capture && /^}/ { done=1; exit }
        END { if (!done) exit 1 }
    ' "$1" >> "$work/check.c"
}
extract "$dpu/dpu_rm.c" reserved_by_other
extract "$dpu/dpu_rm.c" _dpu_rm_reserve_cwb_mux_and_pingpongs
extract "$dpu/dpu_encoder.c" dpu_encoder_is_cwb_pair

cat >> "$work/check.c" <<'C'
static void test_reservation(void)
{
    struct dpu_hw_merge_3d merges[2] = {{0}, {1}};
    struct dpu_hw_pingpong pp[] = {
        { &merges[0] }, { &merges[0] }, { &merges[1] }, { &merges[1] },
    };
    struct dpu_rm rm = {
        .pingpong_blks = { [4] = &pp[0], &pp[1], &pp[2], &pp[3] },
        .cwb_blks = { &pp[0], &pp[1], &pp[2], &pp[3] },
    };
    struct dpu_global_state state = { .mixer_to_crtc_id = { 1, 1, 2, 2 } };
    struct msm_display_topology top = { .num_lm = 2 };
    const uint32_t both[] = { 1, 1, 2, 2 };

    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 1, &top) == 0);
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == 0);
    assert(memcmp(state.cwb_to_crtc_id, both, sizeof(both)) == 0);
    assert(memcmp(state.pingpong_to_crtc_id + 4, both, sizeof(both)) == 0);

    top.num_lm = 1;
    state = (struct dpu_global_state) { .mixer_to_crtc_id = { 0, 0, 0, 2 } };
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == 0);
    assert(state.cwb_to_crtc_id[0] == 0 && state.cwb_to_crtc_id[1] == 2);
    assert(state.pingpong_to_crtc_id[4] == 0 && state.pingpong_to_crtc_id[5] == 2);

    top.num_lm = 2;
    state = (struct dpu_global_state) {
        .mixer_to_crtc_id = { 2, 2, 0, 0 },
        .cwb_to_crtc_id = { 1, 0, 0, 0 },
        .pingpong_to_crtc_id = { [7] = 1 },
    };
    struct dpu_global_state saved = state;
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == -ENAVAIL);
    assert(memcmp(&saved, &state, sizeof(state)) == 0);

    state = (struct dpu_global_state) { .mixer_to_crtc_id = { 2, 0, 2, 0 } };
    saved = state;
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == -ENAVAIL);
    assert(memcmp(&saved, &state, sizeof(state)) == 0);

    state = (struct dpu_global_state) { .mixer_to_crtc_id = { 2, 2, 0, 0 } };
    rm.cwb_blks[0] = NULL;
    rm.pingpong_blks[7] = NULL;
    saved = state;
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == -ENAVAIL);
    assert(memcmp(&saved, &state, sizeof(state)) == 0);

    rm.cwb_blks[0] = &pp[0];
    rm.pingpong_blks[7] = &pp[3];
    pp[1].merge_3d = &merges[1];
    pp[2].merge_3d = NULL;
    assert(_dpu_rm_reserve_cwb_mux_and_pingpongs(&rm, &state, 2, &top) == -ENAVAIL);
    assert(memcmp(&saved, &state, sizeof(state)) == 0);
}

static void test_clones(void)
{
    struct dpu_kms kms = { .catalog = &dpu_sm7675_cfg };
    struct msm_drm_private priv = { .kms = &kms };
    struct drm_device dev = { .dev_private = &priv };
    struct dpu_encoder_virt wb1 = { { DRM_MODE_ENCODER_VIRTUAL, &dev }, { { WB_1 }, 0 } };
    struct dpu_encoder_virt wb2 = { { DRM_MODE_ENCODER_VIRTUAL, &dev }, { { WB_2 }, 0 } };
    struct dpu_encoder_virt dsi = { { DRM_MODE_ENCODER_DSI, &dev }, { { 0 }, 0 } };
    struct dpu_encoder_virt dp = { { DRM_MODE_ENCODER_TMDS, &dev }, { { 0 }, INTF_DP } };
    struct dpu_encoder_virt mst = { { DRM_MODE_ENCODER_DPMST, &dev }, { { 0 }, INTF_DP } };
    struct dpu_encoder_virt hdmi = { { DRM_MODE_ENCODER_TMDS, &dev }, { { 0 }, INTF_HDMI } };

    assert(dpu_encoder_is_cwb_pair(&wb2.base, &dsi.base));
    assert(dpu_encoder_is_cwb_pair(&wb1.base, &dp.base));
    assert(!dpu_encoder_is_cwb_pair(&wb2.base, &dp.base));
    assert(!dpu_encoder_is_cwb_pair(&wb1.base, &wb2.base));
    assert(!dpu_encoder_is_cwb_pair(&wb1.base, &mst.base));
    assert(!dpu_encoder_is_cwb_pair(&wb1.base, &hdmi.base));

    kms.catalog = &other;
    assert(dpu_encoder_is_cwb_pair(&wb2.base, &dsi.base));
    assert(!dpu_encoder_is_cwb_pair(&wb1.base, &dp.base));
}

int main(void)
{
    test_reservation();
    test_clones();
    return 0;
}
C

"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -Wno-sign-compare \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/check.c" -o "$work/check"
ulimit -c 0
"$work/check"
printf 'CWB dual capture, route ownership, rejection and DP SST clone checks passed.\n'
