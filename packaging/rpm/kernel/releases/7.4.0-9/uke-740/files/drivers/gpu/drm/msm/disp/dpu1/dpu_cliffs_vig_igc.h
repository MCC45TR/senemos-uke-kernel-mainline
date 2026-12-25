/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DPU_CLIFFS_VIG_IGC_H
#define DPU_CLIFFS_VIG_IGC_H

#include <asm/byteorder.h>

#include <linux/errno.h>
#include <linux/limits.h>
#include <linux/math64.h>
#include <linux/types.h>

#include <drm/drm_mode.h>

#define CLIFFS_VIG0_SEL		1U
#define CLIFFS_VIG1_SEL		2U
#define CLIFFS_VIG_IGC_PAIRS	128
#define CLIFFS_VIG_IGC_ENTRIES	(2 * CLIFFS_VIG_IGC_PAIRS + 1)
#define CLIFFS_VIG_IGC_WORDS	408
#define CLIFFS_VIG_IGC_OFF_WORDS	5
#define CLIFFS_VIG_IGC_MAX	4095
#define CLIFFS_VIG_IGC_ENABLE	0x100
#define CLIFFS_VIG_IGC_BANK	0x200

static inline bool dpu_cliffs_vig_igc_next_bank(u32 opmode)
{
	return !!(opmode & CLIFFS_VIG_IGC_BANK) ^
	       !!(opmode & CLIFFS_VIG_IGC_ENABLE);
}

static inline u32 dpu_cliffs_vig_igc_component(const struct drm_color_lut32 *sample,
					     unsigned int channel)
{
	u32 value;

	switch (channel) {
	case 0:
		value = sample->red;
		break;
	case 1:
		value = sample->green;
		break;
	default:
		value = sample->blue;
		break;
	}

	return div_u64((u64)value * CLIFFS_VIG_IGC_MAX + U32_MAX / 2, U32_MAX);
}

/*
 * Cliffs rect-0 VIG IGC v6 and REGDMA 3.0. The OEM catalog applies
 * this sub-block to both physical VIG pipes. Their bank states differ.
 */
static inline int dpu_cliffs_vig_igc_encode(const struct drm_color_lut32 *lut,
					    size_t bytes, u32 selector, bool bank,
					    __le32 stream[CLIFFS_VIG_IGC_WORDS])
{
	const u32 base = 0x1d00 - 0x700;
	const u32 write = 1U << 28;
	const u32 modify = 1U << 29;
	const u32 write_indexed = write | modify;
	const u32 write_consecutive = 1U << 30;
	__le32 *out = stream;
	unsigned int channel, i;
	u32 lo, hi;

	if (!lut || !stream || bytes != CLIFFS_VIG_IGC_ENTRIES * sizeof(*lut) ||
	    (selector != CLIFFS_VIG0_SEL && selector != CLIFFS_VIG1_SEL))
		return -EINVAL;
	for (i = 0; i < CLIFFS_VIG_IGC_ENTRIES; i++)
		if (lut[i].reserved)
			return -EINVAL;

	/* REGDMA block selector followed by the exact physical VIG bit. */
	*out++ = cpu_to_le32(0x18180114);
	*out++ = cpu_to_le32(selector);
	for (channel = 0; channel < 3; channel++) {
		*out++ = cpu_to_le32(write | (base + 0x1b0));
		*out++ = 0;
		*out++ = cpu_to_le32(write_indexed | (base + 0x1b4 + channel * 4));
		*out++ = cpu_to_le32(CLIFFS_VIG_IGC_PAIRS);
		for (i = 0; i < CLIFFS_VIG_IGC_PAIRS; i++) {
			lo = dpu_cliffs_vig_igc_component(&lut[2 * i], channel);
			hi = dpu_cliffs_vig_igc_component(&lut[2 * i + 1], channel);
			*out++ = cpu_to_le32(lo | (hi << 16));
		}
	}

	*out++ = cpu_to_le32(write | (base + 0x1c0));
	*out++ = 0;
	*out++ = cpu_to_le32(modify | base);
	*out++ = cpu_to_le32(0x1001f);
	*out++ = cpu_to_le32(CLIFFS_VIG_IGC_ENABLE |
			     (bank ? CLIFFS_VIG_IGC_BANK : 0));
	*out++ = cpu_to_le32(write_consecutive | (base + 0x1c4));
	*out++ = cpu_to_le32(3);
	for (channel = 0; channel < 3; channel++)
		*out++ = cpu_to_le32(dpu_cliffs_vig_igc_component(
					&lut[CLIFFS_VIG_IGC_ENTRIES - 1], channel));

	return 0;
}

static inline void dpu_cliffs_vig_igc_bypass(u32 selector,
					    __le32 stream[CLIFFS_VIG_IGC_OFF_WORDS])
{
	stream[0] = cpu_to_le32(0x18180114);
	stream[1] = cpu_to_le32(selector);
	stream[2] = cpu_to_le32((1U << 29) | (0x1d00 - 0x700));
	stream[3] = cpu_to_le32(0x1001f);
	stream[4] = 0;
}
#endif
