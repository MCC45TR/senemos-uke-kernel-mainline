// SPDX-License-Identifier: GPL-2.0-only
#include <linux/array_size.h>
#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/build_bug.h>
#include <linux/errno.h>
#include <linux/limits.h>
#include <linux/types.h>

#include <asm/byteorder.h>

#include "camss-ife860-caf.h"

#define CDM_WRITE_DMI		0x01000000
#define CDM_REG_CONT		0x03000000
#define CDM_GEN_IRQ		0x06000000
#define CDM_CHANGE_BASE		0x08000000
#define CDM_FIFO0_DEPTH		64

#define CAF_DMI_APERTURE	0xc608
#define CAF_MODULE_CFG		0xc660
#define CAF_GRID_ORIGIN		0xc6e8
#define CAF_ACTIVE_WINDOW	0xc6f0
#define CAF_MODULE_ENABLE	BIT(0)
#define CAF_H_IIR_ENABLE	BIT(17)
#define CAF_V_IIR_ENABLE	BIT(21)
#define CAF_FILTER_ENABLE	(CAF_H_IIR_ENABLE | CAF_V_IIR_ENABLE)
#define CAF_GRID_COLS_DMI	3
#define CAF_GRID_ROWS_DMI	4
#define CAF_DMI_BYTES		(IFE860_CAF_DMI_WORDS * sizeof(__le32))

#define CAF_WINDOW_X		GENMASK(13, 0)
#define CAF_WINDOW_Y		GENMASK(29, 16)
#define CAF_GRID_Y		GENMASK(12, 0)
#define CAF_GRID_COUNT		GENMASK(21, 16)
#define CAF_WINDOW_MARGIN	32

/* Full IFE offsets relative to the RT command dispatcher wrapper. */
static const u32 ife_base[] = { 0, 0xf000, 0x1e000 };

static u32 caf_window(u16 x, u16 y)
{
	return FIELD_PREP(CAF_WINDOW_X, x) | FIELD_PREP(CAF_WINDOW_Y, y);
}

int camss_ife860_caf_encode(unsigned int ife, unsigned int tag, u32 width,
			    u32 height, dma_addr_t dmi_addr,
			    __le32 dmi[2][IFE860_CAF_DMI_WORDS],
			    struct ife860_caf_request *request)
{
	/*
	 * Fitted SM7675 fallback coefficients for a passive contrast
	 * measurement. All writes target the selected IFE and leave CAF
	 * disabled while the window tables are loading.
	 */
	static const struct {
		u16 offset;
		u16 count;
		u32 values[9];
	} ranges[] = {
		{ 0xc658, 3, { 0, 0, CAF_FILTER_ENABLE } },
		{ 0xc668, 2, { 0, 0 } },
		{ 0xc670, 9, { 0, 0, 0, 0, 0x1c85, 0x79fce37b, 0x1c85c5b7,
			       0xe37b0000, 0xf1e0187d } },
		{ 0xc694, 5, { 0x1c85, 0x79fce37b, 0x1c85c5b7, 0xe37b0000,
			       0xf1e0187d } },
		{ CAF_ACTIVE_WINDOW, 2, { 0 } },
		{ 0xc6a8, 1, { 0x33 } },
		{ 0xc6ac, 5, { 0xc8, 0, 0x03081040, 0x0b247144, 0x40d } },
		{ 0xc6c0, 5, { 0xc8, 0, 0x03081040, 0x0b247144, 0x40d } },
		{ 0xc6d4, 2, { 0x10, 0x10 } },
		{ 0xc6dc, 1, { 0 } },
		{ 0xc6e0, 2, { 0, 0 } },
		{ CAF_GRID_ORIGIN, 2, { 0 } },
		{ 0xc6f8, 2, { 0, 0 } },
	};

	struct ife860_caf_grid grid;
	unsigned int i, j;
	__le32 *command = request->commands;
	u32 grid_width, grid_height, right, bottom;
	u32 active_window[2], grid_origin[2];

	static_assert(CAF_DMI_BYTES == 192);
	static_assert(IFE860_CAF_CDM_WORDS == 1 + 2 * ARRAY_SIZE(ranges) + 41 + 6);

	if (ife >= ARRAY_SIZE(ife_base) || tag >= CDM_FIFO0_DEPTH ||
	    dmi_addr % sizeof(__le32))
		return -EINVAL;
	if (dmi_addr > U32_MAX - (2 * CAF_DMI_BYTES - 1))
		return -ERANGE;
	if (width > FIELD_MAX(CAF_WINDOW_X) + 1 ||
	    height > FIELD_MAX(CAF_WINDOW_Y) + 1)
		return -ERANGE;

	/* The fitted fallback uses a centered window covering 40% of each axis. */
	grid.cell_width = (width / 10) & ~1U;
	grid.cell_height = (height * 2 / 15) & ~1U;
	if (grid.cell_width < 16 || grid.cell_height < 16 ||
	    grid.cell_width > 1024 || grid.cell_height > 1024)
		return -ERANGE;

	grid_width = IFE860_CAF_COLUMNS * grid.cell_width;
	grid_height = IFE860_CAF_ROWS * grid.cell_height;
	grid.left = (width - grid_width) / 2;
	grid.top = (height - grid_height) / 2;
	right = grid.left + grid_width + CAF_WINDOW_MARGIN - 1;
	bottom = grid.top + grid_height + CAF_WINDOW_MARGIN - 1;
	if (grid.left < CAF_WINDOW_MARGIN || grid.top < CAF_WINDOW_MARGIN ||
	    grid.top > FIELD_MAX(CAF_GRID_Y) || right >= width || bottom >= height)
		return -ERANGE;

	active_window[0] = caf_window(grid.left - CAF_WINDOW_MARGIN,
				      grid.top - CAF_WINDOW_MARGIN);
	active_window[1] = caf_window(right, bottom);
	grid_origin[0] = FIELD_PREP(CAF_WINDOW_X, grid.left) |
			 FIELD_PREP(CAF_GRID_COUNT, IFE860_CAF_COLUMNS - 1);
	grid_origin[1] = FIELD_PREP(CAF_GRID_Y, grid.top) |
			 FIELD_PREP(CAF_GRID_COUNT, IFE860_CAF_ROWS - 1);

	*command++ = cpu_to_le32(CDM_CHANGE_BASE | ife_base[ife]);
	for (i = 0; i < ARRAY_SIZE(ranges); i++) {
		const u32 *values = ranges[i].values;

		if (ranges[i].offset == CAF_ACTIVE_WINDOW)
			values = active_window;
		else if (ranges[i].offset == CAF_GRID_ORIGIN)
			values = grid_origin;
		*command++ = cpu_to_le32(CDM_REG_CONT | ranges[i].count);
		*command++ = cpu_to_le32(ranges[i].offset);
		for (j = 0; j < ranges[i].count; j++)
			*command++ = cpu_to_le32(values[j]);
	}

	for (i = 0; i < IFE860_CAF_DMI_WORDS; i++) {
		dmi[0][i] = cpu_to_le32(i < IFE860_CAF_COLUMNS ? grid.cell_width - 1 : 0);
		dmi[1][i] = cpu_to_le32(i < IFE860_CAF_ROWS ? grid.cell_height - 1 : 0);
	}

	*command++ = cpu_to_le32(CDM_WRITE_DMI | (CAF_DMI_BYTES - 1));
	*command++ = cpu_to_le32(dmi_addr);
	*command++ = cpu_to_le32(CAF_GRID_COLS_DMI << 24 | CAF_DMI_APERTURE);
	*command++ = cpu_to_le32(CDM_WRITE_DMI | (CAF_DMI_BYTES - 1));
	*command++ = cpu_to_le32(dmi_addr + CAF_DMI_BYTES);
	*command++ = cpu_to_le32(CAF_GRID_ROWS_DMI << 24 | CAF_DMI_APERTURE);

	request->inline_irq[0] = cpu_to_le32(CDM_GEN_IRQ | 1);
	request->inline_irq[1] = cpu_to_le32(tag);
	request->grid = grid;

	return 0;
}

int camss_ife860_caf_encode_enable(unsigned int ife, unsigned int tag, bool enable,
				   struct ife860_caf_enable_request *request)
{
	if (ife >= ARRAY_SIZE(ife_base) || tag >= CDM_FIFO0_DEPTH)
		return -EINVAL;

	request->commands[0] = cpu_to_le32(CDM_CHANGE_BASE | ife_base[ife]);
	request->commands[1] = cpu_to_le32(CDM_REG_CONT | 1);
	request->commands[2] = cpu_to_le32(CAF_MODULE_CFG);
	request->commands[3] = cpu_to_le32(CAF_FILTER_ENABLE |
					  (enable ? CAF_MODULE_ENABLE : 0));
	request->inline_irq[0] = cpu_to_le32(CDM_GEN_IRQ | 1);
	request->inline_irq[1] = cpu_to_le32(tag);

	return 0;
}
