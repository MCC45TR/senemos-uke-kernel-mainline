/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CAMSS_IFE860_RT_CDM_FIFO_H__
#define __CAMSS_IFE860_RT_CDM_FIFO_H__

#include <linux/completion.h>
#include <linux/types.h>

struct device;

enum ife860_cdm_stage {
	IFE860_CDM_LOAD = 1,
	IFE860_CDM_ENABLE,
};

/* The caller serializes operations and keeps the supplier powered. */
struct ife860_cdm_fifo {
	void __iomem *base;
	int irq;
	struct completion done;
	unsigned int reset_acks;
	int result;
	u8 inline_tag;
	bool resetting;
};

int camss_ife860_cdm_fifo_init(struct device *dev, struct ife860_cdm_fifo *fifo,
			       const char *name);
int camss_ife860_cdm_fifo_reset(struct ife860_cdm_fifo *fifo, bool flush);
int camss_ife860_cdm_fifo_submit(struct ife860_cdm_fifo *fifo, u32 commands, u32 inline_irq,
				 enum ife860_cdm_stage stage, unsigned int words);

#endif
