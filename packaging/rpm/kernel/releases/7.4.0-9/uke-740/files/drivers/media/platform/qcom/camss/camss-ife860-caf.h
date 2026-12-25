/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CAMSS_IFE860_CAF_H
#define CAMSS_IFE860_CAF_H

#include <linux/types.h>

#define IFE860_CAF_COLUMNS	4
#define IFE860_CAF_ROWS		3
#define IFE860_CAF_DMI_WORDS	48
#define IFE860_CAF_CDM_WORDS	74
#define IFE860_CAF_ENABLE_WORDS	4

struct ife860_caf_grid {
	u16 left;
	u16 top;
	u16 cell_width;
	u16 cell_height;
};

struct ife860_caf_request {
	struct ife860_caf_grid grid;
	__le32 commands[IFE860_CAF_CDM_WORDS];
	__le32 inline_irq[2];
};

struct ife860_caf_enable_request {
	__le32 commands[IFE860_CAF_ENABLE_WORDS];
	__le32 inline_irq[2];
};

/*
 * Prepare the fitted default contrast grid with CAF disabled. The caller
 * owns the active media route and quiescent IFE. It must complete the DMA
 * request before submitting the separate enable command.
 */
int camss_ife860_caf_encode(unsigned int ife, unsigned int tag, u32 width,
			    u32 height, dma_addr_t dmi_addr,
			    __le32 dmi[2][IFE860_CAF_DMI_WORDS],
			    struct ife860_caf_request *request);
int camss_ife860_caf_encode_enable(unsigned int ife, unsigned int tag, bool enable,
				   struct ife860_caf_enable_request *request);

#endif
