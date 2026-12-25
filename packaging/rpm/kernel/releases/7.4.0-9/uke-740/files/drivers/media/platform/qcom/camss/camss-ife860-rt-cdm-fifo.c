// SPDX-License-Identifier: GPL-2.0-only
/* SM7675 uses the MiCode CDM 2.1 register layout. */

#include <linux/bits.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/jiffies.h>

#include "camss-ife860-caf.h"
#include "camss-ife860-lsc.h"
#include "camss-ife860-rt-cdm-fifo.h"

#define CDM_RESET			0x10
#define CDM_RESET_CORE			BIT(0)
#define CDM_RESET_FLUSH_FIFO0		BIT(3)
#define CDM_CORE_CFG			0x18
#define CDM_AHB_BURST_LENGTH		GENMASK(3, 0)
#define CDM_AHB_BURST_ENABLE		BIT(4)
#define CDM_AHB_STOP_ON_ERROR		BIT(8)
#define CDM_CORE_ENABLE			0x1c
#define CDM_CORE_RUN			BIT(0)
#define CDM_CORE_PAUSE			BIT(1)
#define CDM_IRQ_MASK			0x30
#define CDM_IRQ_CLEAR			0x34
#define CDM_IRQ_CLEAR_CMD		0x38
#define CDM_IRQ_STATUS			0x44
#define CDM_IRQ_RESET_DONE		BIT(0)
#define CDM_IRQ_INLINE			BIT(1)
#define CDM_IRQ_ERRORS			GENMASK(18, 16)
#define CDM_FIFO_BASE			0x50
#define CDM_FIFO_LENGTH			0x54
#define CDM_FIFO_STORE			0x58
#define CDM_FIFO_CONFIG			0x5c
#define CDM_FIFO_DEPTH			64
#define CDM_FIFO_DEPTH_SHIFT		16
#define CDM_FIFO_ARB			BIT(20)
#define CDM_FIFO_TAG_SHIFT		24
#define CDM_FIFO_STRIDE			0x100
#define CDM_FIFO_COUNT			4
#define CDM_PENDING_0_1			0x6c
#define CDM_PENDING_2_3			0x70
#define CDM_PENDING_MASK		(GENMASK(24, 16) | GENMASK(8, 0))
#define CDM_USER_DATA			0x80
#define CDM_FIFO0_TAG			GENMASK(7, 0)
#define CDM_RESET_TIMEOUT_MS		1000
#define CDM_COMMAND_TIMEOUT_MS		2000

static irqreturn_t cdm_fifo_irq(int irq, void *data)
{
	struct ife860_cdm_fifo *fifo = data;
	unsigned int i;
	u32 all = 0, status[CDM_FIFO_COUNT];

	for (i = 0; i < ARRAY_SIZE(status); i++) {
		status[i] = readl(fifo->base + CDM_IRQ_STATUS + i * CDM_FIFO_STRIDE);
		all |= status[i];
	}
	if (!all)
		return IRQ_NONE;

	for (i = 0; i < ARRAY_SIZE(status); i++)
		writel(status[i], fifo->base + CDM_IRQ_CLEAR + i * CDM_FIFO_STRIDE);
	writel(1, fifo->base + CDM_IRQ_CLEAR_CMD);

	if (fifo->result == -EIO)
		return IRQ_HANDLED;

	if ((all & CDM_IRQ_ERRORS) || (!fifo->resetting && (all & CDM_IRQ_RESET_DONE))) {
		fifo->result = -EIO;
		complete(&fifo->done);
	} else if (fifo->resetting) {
		for (i = 0; i < ARRAY_SIZE(status); i++)
			if (status[i] & CDM_IRQ_RESET_DONE)
				fifo->reset_acks |= BIT(i);
		if (fifo->reset_acks == GENMASK(CDM_FIFO_COUNT - 1, 0)) {
			fifo->result = 0;
			complete(&fifo->done);
		}
	} else if ((status[0] & CDM_IRQ_INLINE) &&
		   (readl(fifo->base + CDM_USER_DATA) & CDM_FIFO0_TAG) == fifo->inline_tag) {
		fifo->result = 0;
		complete(&fifo->done);
	}

	return IRQ_HANDLED;
}

int camss_ife860_cdm_fifo_init(struct device *dev, struct ife860_cdm_fifo *fifo,
			       const char *name)
{
	init_completion(&fifo->done);
	return devm_request_irq(dev, fifo->irq, cdm_fifo_irq, IRQF_NO_AUTOEN, name, fifo);
}

static void cdm_fifo_begin(struct ife860_cdm_fifo *fifo, bool resetting, u8 inline_tag)
{
	unsigned int i;

	/* Kernel IRQ is disabled, so clearing stale status cannot wake a new request. */
	cdm_fifo_irq(fifo->irq, fifo);
	reinit_completion(&fifo->done);
	fifo->resetting = resetting;
	fifo->inline_tag = inline_tag;
	fifo->reset_acks = 0;
	fifo->result = -ETIMEDOUT;

	for (i = 0; i < CDM_FIFO_COUNT; i++) {
		u32 mask = CDM_IRQ_ERRORS | CDM_IRQ_RESET_DONE;

		if (!i && !resetting)
			mask |= CDM_IRQ_INLINE;
		writel(mask, fifo->base + CDM_IRQ_MASK + i * CDM_FIFO_STRIDE);
	}
	readl(fifo->base + CDM_IRQ_MASK);
	enable_irq(fifo->irq);
}

static int cdm_fifo_end(struct ife860_cdm_fifo *fifo, unsigned int timeout)
{
	unsigned int i;
	bool completed;

	completed = wait_for_completion_timeout(&fifo->done, msecs_to_jiffies(timeout)) != 0;
	disable_irq(fifo->irq);

	for (i = 0; i < CDM_FIFO_COUNT; i++)
		writel(0, fifo->base + CDM_IRQ_MASK + i * CDM_FIFO_STRIDE);
	cdm_fifo_irq(fifo->irq, fifo);

	/* A late completion cannot validate an expired command. */
	if (!completed && fifo->result != -EIO)
		return -ETIMEDOUT;
	return fifo->result;
}

int camss_ife860_cdm_fifo_reset(struct ife860_cdm_fifo *fifo, bool flush)
{
	u32 command = CDM_RESET_CORE;
	int ret;

	cdm_fifo_begin(fifo, true, 0);
	writel(CDM_CORE_RUN | CDM_CORE_PAUSE, fifo->base + CDM_CORE_ENABLE);
	if (flush)
		command |= CDM_RESET_FLUSH_FIFO0;
	writel(command, fifo->base + CDM_RESET);
	ret = cdm_fifo_end(fifo, CDM_RESET_TIMEOUT_MS);
	if (ret)
		return ret;

	if ((readl(fifo->base + CDM_PENDING_0_1) | readl(fifo->base + CDM_PENDING_2_3)) &
	    CDM_PENDING_MASK)
		return -EBUSY;

	return 0;
}

static void cdm_fifo_store(struct ife860_cdm_fifo *fifo, u32 address, unsigned int bytes,
			   u32 tag, bool arbitrate)
{
	u32 length = (bytes - 1) | (tag << CDM_FIFO_TAG_SHIFT);

	if (arbitrate)
		length |= CDM_FIFO_ARB;
	writel(address, fifo->base + CDM_FIFO_BASE);
	writel(length, fifo->base + CDM_FIFO_LENGTH);
	writel(1, fifo->base + CDM_FIFO_STORE);
}

int camss_ife860_cdm_fifo_submit(struct ife860_cdm_fifo *fifo, u32 commands, u32 inline_irq,
				 enum ife860_cdm_stage stage, unsigned int words)
{
	unsigned int i;

	static_assert(IFE860_LSC_ENABLE_WORDS == IFE860_CAF_ENABLE_WORDS);

	switch (stage) {
	case IFE860_CDM_LOAD:
		if (words != IFE860_LSC_CDM_WORDS && words != IFE860_CAF_CDM_WORDS)
			return -EINVAL;
		break;
	case IFE860_CDM_ENABLE:
		if (words != IFE860_LSC_ENABLE_WORDS)
			return -EINVAL;
		break;
	default:
		return -EINVAL;
	}

	writel(CDM_AHB_STOP_ON_ERROR | CDM_AHB_BURST_ENABLE | CDM_AHB_BURST_LENGTH,
	       fifo->base + CDM_CORE_CFG);
	for (i = 0; i < CDM_FIFO_COUNT; i++)
		writel(i ? 0 : CDM_FIFO_DEPTH << CDM_FIFO_DEPTH_SHIFT,
		       fifo->base + CDM_FIFO_CONFIG + i * CDM_FIFO_STRIDE);

	cdm_fifo_begin(fifo, false, stage);
	writel(CDM_CORE_RUN, fifo->base + CDM_CORE_ENABLE);
	dma_wmb();
	cdm_fifo_store(fifo, commands, words * sizeof(__le32), 0, false);
	cdm_fifo_store(fifo, inline_irq, 2 * sizeof(__le32), stage, true);
	return cdm_fifo_end(fifo, CDM_COMMAND_TIMEOUT_MS);
}
