#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
tree=${1:?kernel source tree required}
compiler=${2:?C compiler required}
out=${3:?fixture output path required}
driver=$tree/drivers/gpu/drm/msm/disp/dpu1/dpu_plane.c

{
    cat <<'FIXTURE'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((intptr_t)(p))
#define MSM_FORMAT_IS_YUV(format) (format)
enum { DRM_COLOR_YCBCR_BT601, DRM_COLOR_YCBCR_BT709, DRM_COLOR_YCBCR_BT2020 };
enum {
    DRM_COLOROP_FM_YCBCR601_FULL_RGB, DRM_COLOROP_FM_YCBCR601_LIMITED_RGB,
    DRM_COLOROP_FM_YCBCR709_FULL_RGB, DRM_COLOROP_FM_YCBCR709_LIMITED_RGB,
    DRM_COLOROP_FM_YCBCR2020_NC_FULL_RGB, DRM_COLOROP_FM_YCBCR2020_NC_LIMITED_RGB,
};
struct dpu_csc_cfg { int reference; };
static const struct dpu_csc_cfg dpu_csc10_YUV2RGB_601L = { 2 };
static const struct dpu_csc_cfg dpu_csc10_yuv2rgb_full[] = { { 1 }, { 3 }, { 5 } };
static const struct dpu_csc_cfg dpu_csc10_yuv2rgb_limited[] = { { 0 }, { 4 }, { 6 } };

struct drm_colorop { unsigned int id; };
struct drm_plane { unsigned int id; };
struct drm_plane_state {
    struct drm_plane *plane;
    struct drm_colorop *color_pipeline;
    bool fb;
};
struct dpu_plane_state {
    struct drm_plane_state base;
    const struct dpu_csc_cfg *colorop_csc;
};
struct dpu_plane {
    struct drm_plane base;
    struct drm_colorop *csc_colorop;
};
struct drm_colorop_state { bool bypass; unsigned int fixed_matrix_type; };
struct drm_atomic_commit { struct drm_colorop_state *selected; };
#define to_dpu_plane(p) ((struct dpu_plane *)(p))
#define to_dpu_plane_state(p) ((struct dpu_plane_state *)(p))

static struct drm_colorop_state *
drm_atomic_get_colorop_state(struct drm_atomic_commit *state, struct drm_colorop *colorop)
{
    assert(colorop);
    return state->selected;
}

static bool msm_framebuffer_format(bool yuv)
{
    return yuv;
}
FIXTURE
    sed -n '/^static const struct dpu_csc_cfg \* const dpu_csc10_colorop_matrices\[\]/,/^}$/p' "$driver"
    cat <<'FIXTURE'
int main(void)
{
    struct drm_colorop owned, other;
    struct dpu_plane plane = { .csc_colorop = &owned };
    struct drm_colorop_state selected = {0};
    struct drm_atomic_commit atomic = { .selected = &selected };
    struct dpu_plane_state state = {
        .base = { .plane = &plane.base, .color_pipeline = &owned, .fb = true },
    };
    for (unsigned i = 0; i < 6; i++) {
        selected.fixed_matrix_type = i;
        assert(dpu_plane_check_colorop(&state.base, &atomic) == 0);
        assert(state.colorop_csc->reference == (int)i + 1);
    }
    selected.fixed_matrix_type = 6;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == -EINVAL && !state.colorop_csc);
    selected.fixed_matrix_type = 0;
    selected.bypass = true;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == -EINVAL);
    state.base.fb = false;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == 0 && !state.colorop_csc);
    selected.bypass = false;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == -EINVAL);
    state.base.fb = true;
    state.base.color_pipeline = &other;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == -EINVAL);
    state.base.color_pipeline = &owned;
    atomic.selected = (void *)(intptr_t)-EDEADLK;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == -EDEADLK);
    state.base.color_pipeline = NULL;
    state.colorop_csc = &dpu_csc10_YUV2RGB_601L;
    assert(dpu_plane_check_colorop(&state.base, &atomic) == 0 && !state.colorop_csc);
    return 0;
}
FIXTURE
} > "$out.c"
"$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=undefined "$out.c" -o "$out"
UBSAN_OPTIONS=halt_on_error=1 "$out"
printf 'VIG matrix selection and rejection paths passed with %s.\n' "$compiler"
