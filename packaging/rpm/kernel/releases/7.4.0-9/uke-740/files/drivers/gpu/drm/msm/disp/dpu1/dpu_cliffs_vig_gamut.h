/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DPU_CLIFFS_VIG_GAMUT_H
#define DPU_CLIFFS_VIG_GAMUT_H

#include <linux/errno.h>
#include <linux/math64.h>
#include <drm/drm_mode.h>

struct drm_property_blob;

struct dpu_cliffs_vig_luts {
	const struct drm_property_blob *igc;
	const struct drm_property_blob *gamut;
	bool gamut_enabled;
};

#define CLIFFS_VIG_GAMUT_EDGE 17U
#define CLIFFS_VIG_GAMUT_ENTRIES (CLIFFS_VIG_GAMUT_EDGE * CLIFFS_VIG_GAMUT_EDGE * CLIFFS_VIG_GAMUT_EDGE)
#define CLIFFS_VIG_GAMUT_PADDED (4U * 1229U)
#define CLIFFS_VIG_GAMUT_TRANSFER_WORDS 6U
#define CLIFFS_VIG_GAMUT_DATA_WORDS (CLIFFS_VIG_GAMUT_PADDED * 3U / 2U)
#define CLIFFS_VIG_GAMUT_WORDS (2U + 2U + CLIFFS_VIG_GAMUT_DATA_WORDS + 3U + 3U)

#define CLIFFS_VIG_GAMUT_SEL0 (1U << 0)
#define CLIFFS_VIG_GAMUT_SEL1 (1U << 1)
#define CLIFFS_VIG_GAMUT_MODE_OFFSET (0x1d00 - 0x700)

/* The VIG v6 IGC and gamut v6.1 share SSPP op mode. Preserve IGC and bit 16. */
#define CLIFFS_VIG_GAMUT_OPMODE_KEEP 0x10300
#define CLIFFS_VIG_GAMUT_ENABLE 1U
#define CLIFFS_VIG_GAMUT_BANK_B (4U << 2)

static inline u16 dpu_cliffs_vig_gamut_sample(u32 value)
{
	return div_u64((u64)value * 1023U + U32_MAX / 2, U32_MAX) << 6;
}

/* DRM red-fast RGB cubes match the interleaved OEM LUTBUS stream. */
static inline int dpu_cliffs_vig_gamut_encode(const struct drm_color_lut32 *lut,
				      size_t bytes, u32 selector, bool bank_b,
				      __le32 stream[CLIFFS_VIG_GAMUT_WORDS])
{
	__le32 *out = stream;
	unsigned int i;
	u16 half = 0;
	bool low = true;

	if (!lut || !stream || bytes != CLIFFS_VIG_GAMUT_ENTRIES * sizeof(*lut) ||
	    (selector != CLIFFS_VIG_GAMUT_SEL0 && selector != CLIFFS_VIG_GAMUT_SEL1))
		return -EINVAL;
	for (i = 0; i < CLIFFS_VIG_GAMUT_ENTRIES; i++)
		if (lut[i].reserved)
			return -EINVAL;

	*out++ = cpu_to_le32(0x18180114);
	*out++ = cpu_to_le32(selector);
	*out++ = cpu_to_le32(0x60000001 | (bank_b ? 1U << 16 : 0));
	*out++ = cpu_to_le32((CLIFFS_VIG_GAMUT_TRANSFER_WORDS << 16) |
			     (CLIFFS_VIG_GAMUT_DATA_WORDS / CLIFFS_VIG_GAMUT_TRANSFER_WORDS));
	for (i = 0; i < CLIFFS_VIG_GAMUT_PADDED; i++) {
		u16 rgb[3] = {};
		unsigned int c;

		if (i < CLIFFS_VIG_GAMUT_ENTRIES) {
			rgb[0] = dpu_cliffs_vig_gamut_sample(lut[i].red);
			rgb[1] = dpu_cliffs_vig_gamut_sample(lut[i].green);
			rgb[2] = dpu_cliffs_vig_gamut_sample(lut[i].blue);
		}
		for (c = 0; c < 3; c++) {
			if (low)
				half = rgb[c];
			else
				*out++ = cpu_to_le32(half | ((u32)rgb[c] << 16));
			low = !low;
		}
	}

	/* Three REGDMA NOPs after LUTBUS data, as in the Cliffs OEM encoder. */
	*out++ = 0;
	*out++ = 0;
	*out++ = 0;
	*out++ = cpu_to_le32((1U << 29) | CLIFFS_VIG_GAMUT_MODE_OFFSET);
	*out++ = cpu_to_le32(CLIFFS_VIG_GAMUT_OPMODE_KEEP);
	*out++ = cpu_to_le32(CLIFFS_VIG_GAMUT_ENABLE |
			     (bank_b ? CLIFFS_VIG_GAMUT_BANK_B : 0));

	return 0;
}

#define CLIFFS_VIG_GAMUT_OFF_WORDS 5U
#define CLIFFS_VIG_GAMUT_MASK 0x1f

static inline bool dpu_cliffs_vig_gamut_next_bank(u32 opmode)
{
	return (opmode & CLIFFS_VIG_GAMUT_MASK) !=
		(CLIFFS_VIG_GAMUT_ENABLE | CLIFFS_VIG_GAMUT_BANK_B);
}

static inline void dpu_cliffs_vig_gamut_bypass(u32 selector,
					     __le32 stream[CLIFFS_VIG_GAMUT_OFF_WORDS])
{
	stream[0] = cpu_to_le32(0x18180114);
	stream[1] = cpu_to_le32(selector);
	stream[2] = cpu_to_le32((1U << 29) | CLIFFS_VIG_GAMUT_MODE_OFFSET);
	stream[3] = cpu_to_le32(CLIFFS_VIG_GAMUT_OPMODE_KEEP);
	stream[4] = 0;
}

#endif
