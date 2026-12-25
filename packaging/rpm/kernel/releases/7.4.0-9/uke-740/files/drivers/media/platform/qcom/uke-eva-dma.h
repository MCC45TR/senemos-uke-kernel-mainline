/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_EVA_DMA_H
#define UKE_EVA_DMA_H

#include <linux/device.h>
#include <linux/dma-mapping.h>
#include <linux/scatterlist.h>

#include "uke-eva-hfi.h"

struct uke_eva_dme_dma_region {
	void *cpu;
	dma_addr_t iova;
	size_t bytes;
};

#define UKE_EVA_DME_PAIR_FRAMES 2

struct uke_eva_dme_dma_image {
	struct uke_eva_dme_dma_region source;
	struct uke_eva_dme_dma_region warped;
	struct uke_eva_dme_dma_region context;
};

struct uke_eva_dme_dma_pair {
	struct uke_eva_dme_dma_image images[UKE_EVA_DME_PAIR_FRAMES];
	struct uke_eva_dme_dma_region config;
	struct uke_eva_dme_dma_region stats;
};

struct uke_eva_dma {
	struct device *eva;
	struct device *pool_device;
	struct iommu_domain *fw_domain;
	void *host;
	void *dsp;
	void *arp;
	dma_addr_t host_iova;
	dma_addr_t backing_dma;
	dma_addr_t dsp_iova;
	dma_addr_t arp_iova;
	dma_addr_t ipcc_iova;
	struct uke_eva_dme_dma_region dme_persist[UKE_EVA_DME_PERSIST_COUNT];
	struct uke_eva_dme_dma_pair dme_pair;
	struct sg_table backing;
	size_t fw_unmapped;
	unsigned int fw_mapped;
	bool pool_attached;
	bool backing_valid;
	bool dsp_mapped;
	bool ipcc_mapped;
	bool firmware_visible;
};

/* Caller serializes operations and holds both devices bound. */
int uke_eva_dma_prepare(struct uke_eva_dma *queues, struct device *eva,
			struct device *pool_device);
int uke_eva_dma_publish(struct uke_eva_dma *queues, void __iomem *registers,
			size_t register_bytes, u64 cookie);
/* The session owner retains the ARP buffer until firmware and DMA retire. */
int uke_eva_dma_prepare_arp(struct uke_eva_dma *queues);
int uke_eva_dma_prepare_dme_persist(struct uke_eva_dma *queues, const u8 *config,
				   size_t bytes,
				   struct uke_eva_dme_buffer buffers[UKE_EVA_DME_PERSIST_COUNT]);
int uke_eva_dma_prepare_dme_pair(struct uke_eva_dma *queues, u32 image_bytes);
/* Index 1 requires completion of index 0 on the same stream. */
int uke_eva_dma_dme_pair_frame(struct uke_eva_dma *queues, unsigned int index,
			       struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT]);
/* Published backing requires stopped PAS, drained IRQs and an idle NoC. */
int uke_eva_dma_release(struct uke_eva_dma *queues, bool quiesced);

#endif
