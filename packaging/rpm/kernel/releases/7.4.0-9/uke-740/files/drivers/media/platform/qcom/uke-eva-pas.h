/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_EVA_PAS_H
#define UKE_EVA_PAS_H

#include <linux/types.h>

struct device;
struct firmware;
struct qcom_pas_context;
struct uke_eva_dma;

enum uke_eva_pas_phase {
	UKE_EVA_PAS_READY,
	UKE_EVA_PAS_ATTEMPTED,
	UKE_EVA_PAS_AUTHENTICATED,
	UKE_EVA_PAS_STOPPED,
	UKE_EVA_PAS_STOP_FAILED,
};

struct uke_eva_pas {
	struct qcom_pas_context *context;
	struct uke_eva_dma *queues;
	const struct firmware *image;
	enum uke_eva_pas_phase phase;
	int stop_error;
	bool suspended;
};

/*
 * Initialize this owner to zero. The caller serializes operations and holds
 * power, MMIO, binding and both DMA devices until after retirement. Stage
 * the fitted image before powering EVA. Stop releases the staged reference
 * on cancellation. An attempted PAS start requires drained IRQs before
 * stop, then confirmed NoC idle before retirement. Before publication,
 * the caller retains ownership of prepared queues.
 */
int uke_eva_pas_prepare(struct uke_eva_pas *pas, struct device *dev);
int uke_eva_pas_stage_image(struct uke_eva_pas *pas);
int uke_eva_pas_start(struct uke_eva_pas *pas, struct uke_eva_dma *queues,
		      void __iomem *regs, size_t register_bytes, u64 cookie);
int uke_eva_pas_suspend(struct uke_eva_pas *pas);
int uke_eva_pas_stop(struct uke_eva_pas *pas, bool irqs_drained);
int uke_eva_pas_retire(struct uke_eva_pas *pas, bool dma_idle);

#endif
