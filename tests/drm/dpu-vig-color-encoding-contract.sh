#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 3 ]]
tree=$(realpath -e -- "$1")
compiler=$2
out=$(realpath -m -- "$3")
dpu=$tree/drivers/gpu/drm/msm/disp/dpu1

cat > "$out.c" <<'C'
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define DPU_CSC_MATRIX_COEFF_SIZE 9
#define DPU_CSC_BIAS_SIZE 3
#define DPU_CSC_CLAMP_SIZE 6
#define DPU_SSPP_CSC_10BIT 3
#define MSM_FORMAT_IS_YUV(fmt) ((fmt)->is_yuv)

enum { DRM_COLOR_YCBCR_BT601, DRM_COLOR_YCBCR_BT709, DRM_COLOR_YCBCR_BT2020 };
enum { DRM_COLOR_YCBCR_LIMITED_RANGE, DRM_COLOR_YCBCR_FULL_RANGE };
struct msm_format { int is_yuv; };
struct drm_plane { void *color_encoding_property; };
struct drm_plane_state {
	struct drm_plane *plane;
	int color_encoding;
	int color_range;
};
struct sspp_cap { unsigned long features; };
struct sspp { struct sspp_cap *cap; };
struct dpu_sw_pipe { struct sspp *sspp; };

static int test_bit(unsigned int bit, const unsigned long *bits)
{
	return (*bits >> bit) & 1;
}
C
sed -n '/^struct dpu_csc_cfg {/,/^};/p' "$dpu/dpu_hw_mdss.h" >> "$out.c"
sed -n '/^const struct dpu_csc_cfg dpu_csc_YUV2RGB_601L = {/,/^};/p; /^const struct dpu_csc_cfg dpu_csc10_YUV2RGB_601L = {/,/^};/p' \
    "$dpu/dpu_hw_util.c" >> "$out.c"
sed -n '/^#define DPU_CSC_S4_9(/,/^static void _dpu_plane_setup_scaler(/{ /^static void _dpu_plane_setup_scaler(/!p; }' \
    "$dpu/dpu_plane.c" >> "$out.c"
cat >> "$out.c" <<'C'

static double clamp(double x, double min, double max)
{
	return fmin(fmax(x, min), max);
}

static int register_coefficient(u32 value)
{
	int s4_9 = (value >> 7) & 0x1fff;

	return s4_9 < 4096 ? s4_9 : s4_9 - 8192;
}

static void test_matrix(const struct dpu_csc_cfg *cfg, int encoding, int full)
{
	static const double kr[] = {0.299, 0.2126, 0.2627};
	static const double kb[] = {0.114, 0.0722, 0.0593};
	const double kg = 1 - kr[encoding] - kb[encoding];
	const int sample[][3] = {
		{0, 512, 512}, {64, 512, 512}, {940, 512, 512}, {1023, 512, 512},
		{512, 256, 600}, {512, 600, 400}, {300, 960, 64}, {740, 60, 970},
	};
	const int black = full ? 0 : 64;
	const int white = full ? 1023 : 940;
	const int cmin = full ? 0 : 64;
	const int cmax = full ? 1023 : 960;

	assert(cfg->csc_pre_lv[0] == (u32)black && cfg->csc_pre_lv[1] == (u32)white);
	for (unsigned int i = 0; i < ARRAY_SIZE(sample); i++) {
		double y = (clamp(sample[i][0], black, white) - black) * 1023 / (white - black);
		double cb = (clamp(sample[i][1], cmin, cmax) - 512) * 1023 / (full ? 1023 : 896);
		double cr = (clamp(sample[i][2], cmin, cmax) - 512) * 1023 / (full ? 1023 : 896);
		const double r = y + 2 * (1 - kr[encoding]) * cr;
		const double b = y + 2 * (1 - kb[encoding]) * cb;
		const double expected[] = {r, (y - kr[encoding] * r - kb[encoding] * b) / kg, b};

		for (unsigned int row = 0; row < ARRAY_SIZE(expected); row++) {
			double output = 0;
			for (unsigned int col = 0; col < ARRAY_SIZE(sample[i]); col++) {
				double input = clamp(sample[i][col], cfg->csc_pre_lv[col * 2],
						     cfg->csc_pre_lv[col * 2 + 1]);
				input += (int16_t)cfg->csc_pre_bv[col];
				output += register_coefficient(cfg->csc_mv[row * 3 + col]) * input / 512;
			}
			output += (int16_t)cfg->csc_post_bv[row];
			output = clamp(output, cfg->csc_post_lv[row * 2], cfg->csc_post_lv[row * 2 + 1]);
			assert(fabs(output - clamp(expected[row], 0, 1023)) < 2.0);
		}
	}
}

int main(void)
{
	struct drm_plane plane = { .color_encoding_property = &plane };
	struct drm_plane_state state = { .plane = &plane };
	struct sspp_cap cap = { .features = 1UL << DPU_SSPP_CSC_10BIT };
	struct sspp sspp = { .cap = &cap };
	struct dpu_sw_pipe pipe = { .sspp = &sspp };
	const struct msm_format rgb = {0};
	const struct msm_format yuv = {1};

	assert(!_dpu_plane_get_csc(&pipe, &rgb, &state));
	assert(_dpu_plane_get_csc(&pipe, &yuv, &state) == &dpu_csc10_YUV2RGB_601L);
	for (int encoding = DRM_COLOR_YCBCR_BT601; encoding <= DRM_COLOR_YCBCR_BT2020; encoding++) {
		state.color_encoding = encoding;
		state.color_range = DRM_COLOR_YCBCR_FULL_RANGE;
		test_matrix(_dpu_plane_get_csc(&pipe, &yuv, &state), encoding, 1);
		if (encoding != DRM_COLOR_YCBCR_BT601) {
			state.color_range = DRM_COLOR_YCBCR_LIMITED_RANGE;
			test_matrix(_dpu_plane_get_csc(&pipe, &yuv, &state), encoding, 0);
		}
	}
	plane.color_encoding_property = NULL;
	assert(_dpu_plane_get_csc(&pipe, &yuv, &state) == &dpu_csc10_YUV2RGB_601L);
	plane.color_encoding_property = &plane;
	state.color_encoding = -1;
	assert(_dpu_plane_get_csc(&pipe, &yuv, &state) == &dpu_csc10_YUV2RGB_601L);
	cap.features = 0;
	assert(_dpu_plane_get_csc(&pipe, &yuv, &state) == &dpu_csc_YUV2RGB_601L);
	puts("VIG 10-bit CSC encodings, range and legacy paths verified.");
}
C

"$compiler" -std=c11 -Wall -Wextra -Werror -O2 "$out.c" -lm -o "$out"
"$out"
