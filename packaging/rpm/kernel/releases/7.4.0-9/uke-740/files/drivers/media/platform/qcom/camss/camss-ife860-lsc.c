// SPDX-License-Identifier: GPL-2.0-only

#include <linux/array_size.h>
#include <linux/bits.h>
#include <linux/build_bug.h>
#include <linux/errno.h>
#include <linux/limits.h>
#include <linux/types.h>

#include <asm/byteorder.h>

#include "camss-ife860-lsc.h"

#define CDM_WRITE_DMI		0x01000000
#define CDM_REG_CONT		0x03000000
#define CDM_GEN_IRQ		0x06000000
#define CDM_CHANGE_BASE		0x08000000
#define LSC_DMI_APERTURE	0x4308
#define LSC_MODULE_CFG		0x4360
#define LSC_MODULE_ENABLE	BIT(0)
#define LSC_MESH_BYTES		(IFE860_LSC_MESH_WORDS * sizeof(__le32))
#define LSC_CURVE_BYTES		(IFE860_LSC_CURVE_WORDS * sizeof(__le32))
#define LSC_DMI_BYTES		(IFE860_LSC_DMI_WORDS * sizeof(__le32))
#define LSC_REGISTER_GROUPS	3
#define LSC_DMI_TABLES		7
#define CDM_FIFO0_DEPTH		64

/* Full IFE offsets relative to the RT wrapper on SM7675. */
static const u32 ife_base[] = { 0, 0xf000, 0x1e000 };

static_assert(LSC_MESH_BYTES == 884);
static_assert(LSC_CURVE_BYTES == 1024);
static_assert(LSC_DMI_BYTES == 6748);
static_assert(IFE860_LSC_CDM_WORDS == 1 + 2 * LSC_REGISTER_GROUPS +
	      IFE860_LSC_REG_WORDS + 3 * LSC_DMI_TABLES);

static int lsc_pack_dmi(const struct ife860_lsc_tables *tables,
			__le32 dmi[IFE860_LSC_DMI_WORDS])
{
	unsigned int i, plane;

	for (i = 0; i < IFE860_LSC_MESH_WORDS; i++) {
		for (plane = 0; plane < ARRAY_SIZE(tables->mesh); plane++)
			if (tables->mesh[plane][i] > 0x3fff)
				return -ERANGE;

		if (tables->mesh_low[i] > 0xfff || tables->mesh_high[i] > 0x3ffff)
			return -ERANGE;
	}

	for (i = 0; i < IFE860_LSC_MESH_WORDS; i++) {
		u32 first = tables->mesh[0][i] | (u32)tables->mesh[1][i] << 14;
		u32 second = tables->mesh[3][i] | (u32)tables->mesh[2][i] << 14;
		u32 third = tables->mesh_low[i] | tables->mesh_high[i] << 12;

		dmi[i] = cpu_to_le32(first);
		dmi[IFE860_LSC_MESH_WORDS + i] = cpu_to_le32(second);
		dmi[2 * IFE860_LSC_MESH_WORDS + i] = cpu_to_le32(third);
	}

	dmi += 3 * IFE860_LSC_MESH_WORDS;
	for (i = 0; i < IFE860_LSC_CURVE_WORDS; i++) {
		dmi[i] = cpu_to_le32(tables->curve4[i]);
		dmi[IFE860_LSC_CURVE_WORDS + i] = cpu_to_le32(tables->curve5[i]);
		dmi[2 * IFE860_LSC_CURVE_WORDS + i] = cpu_to_le32((s32)tables->curve7[i]);
		dmi[3 * IFE860_LSC_CURVE_WORDS + i] = cpu_to_le32(tables->curve6[i]);
	}

	return 0;
}

int camss_ife860_lsc_encode(const struct ife860_lsc_tables *tables,
			    const u32 registers[IFE860_LSC_REG_WORDS],
			    unsigned int ife, unsigned int bank, bool enable,
			    unsigned int tag, dma_addr_t dmi_addr,
			    __le32 dmi[IFE860_LSC_DMI_WORDS],
			    struct ife860_lsc_cdm_request *request)
{
	static const struct {
		u16 offset;
		u16 count;
	} ranges[LSC_REGISTER_GROUPS] = {
		{ 0x4358, 3 }, { 0x4368, 23 }, { 0x43c4, 9 },
	};
	static const u8 selectors[LSC_DMI_TABLES] = { 1, 2, 3, 4, 5, 7, 6 };
	__le32 *command = request->commands;
	unsigned int i, reg;
	u32 address;
	int ret;

	if (ife >= ARRAY_SIZE(ife_base) || bank > 1 || tag >= CDM_FIFO0_DEPTH ||
	    dmi_addr % sizeof(*dmi))
		return -EINVAL;

	if (dmi_addr > U32_MAX - (LSC_DMI_BYTES - 1))
		return -ERANGE;

	ret = lsc_pack_dmi(tables, dmi);
	if (ret)
		return ret;

	*command++ = cpu_to_le32(CDM_CHANGE_BASE | ife_base[ife]);
	for (i = 0, reg = 0; i < ARRAY_SIZE(ranges); i++) {
		*command++ = cpu_to_le32(CDM_REG_CONT | ranges[i].count);
		*command++ = cpu_to_le32(ranges[i].offset);
		for (unsigned int j = 0; j < ranges[i].count; j++, reg++) {
			u32 value = registers[reg];

			/* The first two register words select the same bank. */
			if (reg < 2)
				value = (value & ~1U) | bank;
			else if (reg == IFE860_LSC_MODULE_CFG_INDEX)
				value = (value & ~LSC_MODULE_ENABLE) | enable;

			*command++ = cpu_to_le32(value);
		}
	}

	address = dmi_addr;
	for (i = 0; i < ARRAY_SIZE(selectors); i++) {
		u32 size = i < 3 ? LSC_MESH_BYTES : LSC_CURVE_BYTES;

		*command++ = cpu_to_le32(CDM_WRITE_DMI | (size - 1));
		*command++ = cpu_to_le32(address);
		*command++ = cpu_to_le32((u32)selectors[i] << 24 | LSC_DMI_APERTURE);
		if (i + 1 < ARRAY_SIZE(selectors))
			address += size;
	}

	request->inline_irq[0] = cpu_to_le32(CDM_GEN_IRQ | 1);
	request->inline_irq[1] = cpu_to_le32(tag);
	return 0;
}

int camss_ife860_lsc_encode_enable(unsigned int ife, unsigned int tag, u32 module_cfg,
				   struct ife860_lsc_enable_request *request)
{
	if (ife >= ARRAY_SIZE(ife_base) || tag >= CDM_FIFO0_DEPTH)
		return -EINVAL;

	request->commands[0] = cpu_to_le32(CDM_CHANGE_BASE | ife_base[ife]);
	request->commands[1] = cpu_to_le32(CDM_REG_CONT | 1);
	request->commands[2] = cpu_to_le32(LSC_MODULE_CFG);
	request->commands[3] = cpu_to_le32(module_cfg | LSC_MODULE_ENABLE);
	request->inline_irq[0] = cpu_to_le32(CDM_GEN_IRQ | 1);
	request->inline_irq[1] = cpu_to_le32(tag);
	return 0;
}
