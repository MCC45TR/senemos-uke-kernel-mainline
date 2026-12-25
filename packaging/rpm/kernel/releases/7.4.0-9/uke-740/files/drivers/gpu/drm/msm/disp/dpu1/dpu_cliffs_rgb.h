/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DPU_CLIFFS_RGB_H
#define DPU_CLIFFS_RGB_H

#include <linux/bitops.h>
#include <linux/errno.h>
#include <linux/types.h>

#include <drm/drm_colorop.h>
#include <drm/drm_mode.h>

/* Cliffs SSPP rect 0 / SOLO, relative to the VIG source pipe. */
#define CLIFFS_FP16_OPMODE		0x200
#define CLIFFS_UCSC_OPMODE		0x700
#define CLIFFS_FP16_GC_SRGB		BIT(4)
#define CLIFFS_FP16_GC_MASK		GENMASK(7, 3)
#define CLIFFS_UCSC_IGC_ENABLE		BIT(1)
#define CLIFFS_UCSC_IGC_MODE		GENMASK(10, 8)
#define CLIFFS_UCSC_IGC_GAMMA22		BIT(9)
#define CLIFFS_UCSC_GC_ENABLE		BIT(4)
#define CLIFFS_UCSC_GC_MODE		GENMASK(6, 5)
#define CLIFFS_UCSC_GC_GAMMA22		BIT(6)
#define CLIFFS_RGB_CSC_ENABLE		BIT(2)
#define CLIFFS_RGB_CSC_CLAMP_WIDE	0x7fffffffU
#define CLIFFS_RGB_CSC_CLAMP_NORMAL	0x3c000000U
#define CLIFFS_RGB_CSC_WORDS		10

#define CLIFFS_UCSC_CURVES_MASK		(CLIFFS_UCSC_IGC_ENABLE | CLIFFS_UCSC_IGC_MODE | \
					 CLIFFS_UCSC_GC_ENABLE | CLIFFS_UCSC_GC_MODE)

struct dpu_cliffs_rgb_state {
	u32 fp16;
	u32 ucsc;
	u32 csc[CLIFFS_RGB_CSC_WORDS];
};

/*
 * Only match standard DRM curves with known hardware definitions. The OEM
 * FP16 inverse curve has no documented transfer equation. PQ on the hardware
 * has no demonstrated match for DRM's 125x unit scale.
 */
static inline int dpu_cliffs_rgb_decode(bool fp16, enum drm_colorop_curve_1d_type type,
				       struct dpu_cliffs_rgb_state *curves)
{
	if (fp16)
		return -EINVAL;

	switch (type) {
	case DRM_COLOROP_1D_CURVE_SRGB_EOTF:
		curves->ucsc |= CLIFFS_UCSC_IGC_ENABLE;
		return 0;
	case DRM_COLOROP_1D_CURVE_GAMMA22:
		curves->ucsc |= CLIFFS_UCSC_IGC_ENABLE | CLIFFS_UCSC_IGC_GAMMA22;
		return 0;
	default:
		return -EINVAL;
	}
}

static inline int dpu_cliffs_rgb_encode(bool fp16, enum drm_colorop_curve_1d_type type,
				       struct dpu_cliffs_rgb_state *curves)
{
	switch (type) {
	case DRM_COLOROP_1D_CURVE_SRGB_INV_EOTF:
		if (fp16)
			curves->fp16 |= CLIFFS_FP16_GC_SRGB;
		else
			curves->ucsc |= CLIFFS_UCSC_GC_ENABLE;
		return 0;
	case DRM_COLOROP_1D_CURVE_GAMMA22_INV:
		if (fp16)
			return -EINVAL;
		curves->ucsc |= CLIFFS_UCSC_GC_ENABLE | CLIFFS_UCSC_GC_GAMMA22;
		return 0;
	default:
		return -EINVAL;
	}
}

/*
 * Convert an accepted S31.32 sign-magnitude coefficient toward zero to
 * binary16. Limit the first DRM integration to coefficients in [-8, 8].
 * The ordinary SDR matrices are representable without exponent saturation.
 */
static inline int dpu_cliffs_rgb_coefficient(u64 value, u16 *half)
{
	u64 magnitude = value & ~BIT_ULL(63);
	u16 sign = value & BIT_ULL(63) ? BIT(15) : 0;
	unsigned int order;

	if (magnitude > (8ULL << 32))
		return -ERANGE;
	if (!magnitude) {
		*half = 0;
		return 0;
	}

	order = fls64(magnitude) - 1;
	if (order < 18) {
		u16 fraction = magnitude >> 8;

		*half = fraction ? sign | fraction : 0;
	} else {
		*half = sign | ((order - 17) << 10) |
			((magnitude >> (order - 10)) & GENMASK(9, 0));
	}
	return 0;
}

/* Six coefficient words, then R/G/B input bounds and output bounds. */
static inline int dpu_cliffs_rgb_matrix(bool fp16, const struct drm_color_ctm_3x4 *ctm,
				       struct dpu_cliffs_rgb_state *curves)
{
	unsigned int i;
	int ret;

	for (i = 0; i < 6; i++) {
		u16 lower, upper;

		ret = dpu_cliffs_rgb_coefficient(ctm->matrix[2 * i], &lower);
		if (ret)
			return ret;
		ret = dpu_cliffs_rgb_coefficient(ctm->matrix[2 * i + 1], &upper);
		if (ret)
			return ret;
		curves->csc[i] = lower | ((u32)upper << 16);
	}

	for (; i < 9; i++)
		curves->csc[i] = CLIFFS_RGB_CSC_CLAMP_WIDE;
	curves->csc[9] = CLIFFS_RGB_CSC_CLAMP_NORMAL;
	if (fp16)
		curves->fp16 |= CLIFFS_RGB_CSC_ENABLE;
	else
		curves->ucsc |= CLIFFS_RGB_CSC_ENABLE;
	return 0;
}

#endif
