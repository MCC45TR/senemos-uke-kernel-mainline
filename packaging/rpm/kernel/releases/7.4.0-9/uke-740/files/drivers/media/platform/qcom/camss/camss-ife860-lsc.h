/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CAMSS_IFE860_LSC_H__
#define __CAMSS_IFE860_LSC_H__

#include <linux/types.h>

#define IFE860_LSC_MESH_WORDS		(17 * 13)
#define IFE860_LSC_CURVE_WORDS		256
#define IFE860_LSC_DMI_WORDS		(3 * IFE860_LSC_MESH_WORDS +	\
					 4 * IFE860_LSC_CURVE_WORDS)
#define IFE860_LSC_REG_WORDS		35
#define IFE860_LSC_MODULE_CFG_INDEX	2
#define IFE860_LSC_CDM_WORDS		63
#define IFE860_LSC_ENABLE_WORDS		4

/*
 * Planes are in LSC501 hardware mesh-slot order. The curves are supplied in
 * the native widths and signedness of the LSC501 packed configuration.
 */
struct ife860_lsc_tables {
	u16 mesh[4][IFE860_LSC_MESH_WORDS];
	u16 mesh_low[IFE860_LSC_MESH_WORDS];
	u32 mesh_high[IFE860_LSC_MESH_WORDS];
	u16 curve4[IFE860_LSC_CURVE_WORDS];
	u16 curve5[IFE860_LSC_CURVE_WORDS];
	s16 curve7[IFE860_LSC_CURVE_WORDS];
	u16 curve6[IFE860_LSC_CURVE_WORDS];
};

struct ife860_lsc_cdm_request {
	__le32 commands[IFE860_LSC_CDM_WORDS];
	__le32 inline_irq[2];
};

struct ife860_lsc_enable_request {
	__le32 commands[IFE860_LSC_ENABLE_WORDS];
	__le32 inline_irq[2];
};

/*
 * Buffers may not overlap. The caller owns the mapping for the RT CDM device
 * and submits commands and inline_irq as separate FIFO0 entries.
 * Serialization performs no hardware access. Both outputs stay unchanged
 * on error.
 */
int camss_ife860_lsc_encode(const struct ife860_lsc_tables *tables,
			    const u32 registers[IFE860_LSC_REG_WORDS],
			    unsigned int ife, unsigned int bank, bool enable,
			    unsigned int tag, dma_addr_t dmi_addr,
			    __le32 dmi[IFE860_LSC_DMI_WORDS],
			    struct ife860_lsc_cdm_request *request);

int camss_ife860_lsc_encode_enable(unsigned int ife, unsigned int tag, u32 module_cfg,
				   struct ife860_lsc_enable_request *request);

#endif
