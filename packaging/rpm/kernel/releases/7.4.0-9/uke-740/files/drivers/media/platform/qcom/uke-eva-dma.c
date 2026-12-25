/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Cliffs VPU5 register layout and queue publication order derived from
 * cvp_hfi_io.h and cvp_hfi.c in the GPL-2.0-only Qualcomm EVA driver.
 * Copyright (c) 2018-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2023-2025, Qualcomm Innovation Center, Inc. All rights reserved.
 */
#include <linux/align.h>
#include <linux/dma-map-ops.h>
#include <linux/io.h>
#include <linux/iommu.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/sizes.h>

#include "uke-eva-dma.h"

#define EVA_POOL_SIZE SZ_4M
#define EVA_HFI_REG_BYTES SZ_1M
#define EVA_IPCC_BASE 0x00400000
#define EVA_IPCC_SIZE SZ_1M

#define EVA_HFI_DSP_QTBL_ADDR 0xa0034
#define EVA_HFI_DSP_UC_REGION_ADDR 0xa0038
#define EVA_HFI_DSP_UC_REGION_SIZE 0xa003c
#define EVA_HFI_QTBL_INFO 0xa0050
#define EVA_HFI_QTBL_ADDR 0xa0054
#define EVA_HFI_SFR_ADDR 0xa005c
#define EVA_HFI_MMAP_ADDR 0xa0060
#define EVA_HFI_UC_REGION_ADDR 0xa0064
#define EVA_HFI_UC_REGION_SIZE 0xa0068
#define EVA_HFI_IRQ_MASK 0xb0010

struct eva_fw_mapping {
	const char *property;
	u32 iova;
	u32 bytes;
	u32 phys;
	bool mmio;
};

/*
 * The fitted cvp_hlos stream also has fixed firmware addresses above the
 * DMA allocator's aperture. The fitted DT must match all four mappings.
 */
static const struct eva_fw_mapping eva_fw_mappings[] = {
	{ "ipclite_mappings", 0xfe500000, SZ_1M, 0x82600000, false },
	{ "hwmutex_mappings", 0xffb00000, SZ_8K, 0x01f4a000, true },
	{ "aon_mappings", 0xff80f000, SZ_4K, 0x0abe0000, true },
	{ "aon_timer_mappings", 0xffa00000, SZ_4K, 0x0c220000, true },
};

static int eva_dma_map_firmware(struct uke_eva_dma *queues,
				struct iommu_domain *domain)
{
	const struct eva_fw_mapping *mapping;
	const struct reserved_mem *region;
	struct device_node *node;
	u32 cells[3];
	unsigned int i;
	bool valid;
	int prot, ret;

	node = of_find_node_by_path("/reserved-memory/global_sync_region@82600000");
	if (!node)
		return -ENODEV;
	region = of_reserved_mem_lookup(node);
	valid = region && of_property_present(node, "no-map") &&
		region->base == eva_fw_mappings[0].phys &&
		region->size == eva_fw_mappings[0].bytes;
	of_node_put(node);
	if (!valid)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(eva_fw_mappings); i++) {
		mapping = &eva_fw_mappings[i];
		node = queues->eva->of_node;
		if (of_property_count_u32_elems(node, mapping->property) != ARRAY_SIZE(cells) ||
		    of_property_read_u32_array(node, mapping->property, cells, ARRAY_SIZE(cells)) ||
		    cells[0] != mapping->iova || cells[1] != mapping->bytes ||
		    cells[2] != mapping->phys || mapping->iova <= domain->geometry.aperture_end)
			return dev_err_probe(queues->eva, -EINVAL,
					     "invalid EVA firmware mapping %s\n", mapping->property);
	}

	queues->fw_domain = domain;
	for (i = 0; i < ARRAY_SIZE(eva_fw_mappings); i++) {
		mapping = &eva_fw_mappings[i];
		prot = IOMMU_READ | IOMMU_WRITE | (mapping->mmio ? IOMMU_MMIO : 0);
		ret = iommu_map(domain, mapping->iova, mapping->phys,
				mapping->bytes, prot, GFP_KERNEL);
		if (ret)
			return dev_err_probe(queues->eva, ret,
					     "failed to map EVA firmware region %s\n", mapping->property);
		queues->fw_mapped++;
	}

	return 0;
}

static int eva_dma_unmap_firmware(struct uke_eva_dma *queues)
{
	while (queues->fw_mapped) {
		const struct eva_fw_mapping *mapping = &eva_fw_mappings[queues->fw_mapped - 1];
		size_t remaining = mapping->bytes - queues->fw_unmapped;
		size_t unmapped;

		unmapped = iommu_unmap(queues->fw_domain, mapping->iova + queues->fw_unmapped,
				       remaining);
		if (unmapped != remaining) {
			queues->fw_unmapped += unmapped;
			dev_err_ratelimited(queues->eva, "incomplete EVA firmware unmap for %s\n",
					    mapping->property);
			return -EIO;
		}
		queues->fw_unmapped = 0;
		queues->fw_mapped--;
	}

	return 0;
}

static void eva_dma_free_region(struct uke_eva_dma *queues,
				struct uke_eva_dme_dma_region *region)
{
	if (region->cpu)
		dma_free_coherent(queues->eva, region->bytes, region->cpu, region->iova);
	*region = (struct uke_eva_dme_dma_region) { };
}

static int eva_dma_alloc_region(struct uke_eva_dma *queues,
				struct uke_eva_dme_dma_region *region, u32 bytes)
{
	region->bytes = bytes;
	region->cpu = dma_alloc_coherent(queues->eva, bytes, &region->iova, GFP_KERNEL);
	if (!region->cpu)
		return -ENOMEM;
	if (!IS_ALIGNED(region->iova, SZ_4K) ||
	    !uke_eva_hfi_iova_in_window(region->iova, region->bytes))
		return -ERANGE;
	return 0;
}

static struct uke_eva_dme_buffer
eva_dma_buffer(const struct uke_eva_dme_dma_region *region)
{
	return (struct uke_eva_dme_buffer) { .iova = region->iova, .bytes = region->bytes };
}

static void eva_dma_free_dme_pair(struct uke_eva_dma *queues)
{
	struct uke_eva_dme_dma_pair *pair = &queues->dme_pair;
	unsigned int i;

	for (i = 0; i < UKE_EVA_DME_PAIR_FRAMES; i++) {
		eva_dma_free_region(queues, &pair->images[i].source);
		eva_dma_free_region(queues, &pair->images[i].warped);
		eva_dma_free_region(queues, &pair->images[i].context);
	}
	eva_dma_free_region(queues, &pair->config);
	eva_dma_free_region(queues, &pair->stats);
}

static void eva_dma_free_dme_persist(struct uke_eva_dma *queues)
{
	unsigned int i;

	for (i = 0; i < UKE_EVA_DME_PERSIST_COUNT; i++)
		eva_dma_free_region(queues, &queues->dme_persist[i]);
}

int uke_eva_dma_release(struct uke_eva_dma *queues, bool quiesced)
{
	int ret;

	if (queues->firmware_visible && !quiesced)
		return -EBUSY;
	ret = eva_dma_unmap_firmware(queues);
	if (ret)
		return ret;
	eva_dma_free_dme_pair(queues);
	eva_dma_free_dme_persist(queues);
	if (queues->arp)
		dma_free_coherent(queues->eva, UKE_EVA_ARP_BYTES,
				  queues->arp, queues->arp_iova);
	if (queues->ipcc_mapped)
		dma_unmap_resource(queues->eva, queues->ipcc_iova, EVA_IPCC_SIZE,
				   DMA_BIDIRECTIONAL, 0);
	if (queues->dsp_mapped)
		dma_unmap_sgtable(queues->eva, &queues->backing, DMA_BIDIRECTIONAL, 0);
	if (queues->backing_valid)
		sg_free_table(&queues->backing);
	if (queues->dsp)
		dma_free_coherent(queues->pool_device, UKE_EVA_CDSP_BYTES,
				  queues->dsp, queues->backing_dma);
	if (queues->host)
		dma_free_coherent(queues->eva, UKE_EVA_HOST_BYTES, queues->host,
				  queues->host_iova);
	if (queues->pool_attached)
		of_reserved_mem_device_release(queues->pool_device);
	memset(queues, 0, sizeof(*queues));
	return 0;
}

int uke_eva_dma_prepare_arp(struct uke_eva_dma *queues)
{
	dma_addr_t iova;
	void *arp;

	if (!queues->eva || !queues->firmware_visible)
		return -EHOSTDOWN;
	if (queues->arp)
		return -EBUSY;
	arp = dma_alloc_coherent(queues->eva, UKE_EVA_ARP_BYTES, &iova, GFP_KERNEL);
	if (!arp)
		return -ENOMEM;
	if (!uke_eva_hfi_iova_in_window(iova, UKE_EVA_ARP_BYTES) || !IS_ALIGNED(iova, SZ_4K)) {
		dma_free_coherent(queues->eva, UKE_EVA_ARP_BYTES, arp, iova);
		return -ERANGE;
	}
	queues->arp = arp;
	queues->arp_iova = iova;
	return 0;
}

int uke_eva_dma_prepare_dme_persist(struct uke_eva_dma *queues, const u8 *config,
				   size_t bytes,
				   struct uke_eva_dme_buffer buffers[UKE_EVA_DME_PERSIST_COUNT])
{
	struct uke_eva_dme_persist_sizes sizes;
	unsigned int i;
	int ret;

	if (!queues->eva || !queues->firmware_visible)
		return -EHOSTDOWN;
	if (queues->dme_persist[0].cpu)
		return -EBUSY;
	if (!buffers)
		return -EINVAL;
	ret = uke_eva_hfi_dme_persist_sizes(config, bytes, &sizes);
	if (ret)
		return ret;

	for (i = 0; i < UKE_EVA_DME_PERSIST_COUNT; i++) {
		ret = eva_dma_alloc_region(queues, &queues->dme_persist[i],
					   i == 0 ? sizes.first : sizes.second);
		if (ret)
			goto unmap;
	}

	for (i = 0; i < UKE_EVA_DME_PERSIST_COUNT; i++)
		buffers[i] = eva_dma_buffer(&queues->dme_persist[i]);
	return 0;

unmap:
	/* A failed preparation has published neither address to firmware. */
	eva_dma_free_dme_persist(queues);
	return ret;
}

int uke_eva_dma_prepare_dme_pair(struct uke_eva_dma *queues, u32 image_bytes)
{
	struct uke_eva_dme_dma_pair *pair = &queues->dme_pair;
	struct uke_eva_dme_dma_region *regions[] = {
		&pair->images[0].source, &pair->images[0].warped, &pair->images[0].context,
		&pair->images[1].source, &pair->images[1].warped, &pair->images[1].context,
		&pair->config, &pair->stats,
	};
	const u32 sizes[] = {
		image_bytes, image_bytes, UKE_EVA_DME_CONTEXT_BYTES,
		image_bytes, image_bytes, UKE_EVA_DME_CONTEXT_BYTES,
		UKE_EVA_DME_FRAME_CONFIG_BYTES, UKE_EVA_DME_STATS_BYTES,
	};
	unsigned int i;
	int ret;

	if (!queues->eva || !queues->firmware_visible)
		return -EHOSTDOWN;
	if (!image_bytes)
		return -EINVAL;
	if (pair->stats.cpu)
		return -EBUSY;

	for (i = 0; i < ARRAY_SIZE(regions); i++) {
		ret = eva_dma_alloc_region(queues, regions[i], sizes[i]);
		if (ret) {
			eva_dma_free_dme_pair(queues);
			return ret;
		}
	}
	return 0;
}

int uke_eva_dma_dme_pair_frame(struct uke_eva_dma *queues, unsigned int index,
			       struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT])
{
	struct uke_eva_dme_dma_pair *pair = &queues->dme_pair;
	const struct uke_eva_dme_dma_image *first = &pair->images[0];
	const struct uke_eva_dme_dma_image *image;
	int ret;

	if (!buffers || index >= UKE_EVA_DME_PAIR_FRAMES)
		return -EINVAL;
	if (!pair->stats.cpu)
		return -ENODATA;

	ret = uke_eva_hfi_dme_frame_config(pair->config.cpu, pair->config.bytes, index == 0);
	if (ret < 0)
		return ret;
	memset(pair->stats.cpu, 0, pair->stats.bytes);

	/* With GCE disabled the first source also supplies the anchor image. */
	image = &pair->images[index];
	memset(buffers, 0, sizeof(*buffers) * UKE_EVA_DME_BUFFER_COUNT);
	buffers[UKE_EVA_DME_SOURCE_SLOT] = eva_dma_buffer(&image->source);
	buffers[UKE_EVA_DME_WARPED_SLOT] = eva_dma_buffer(&image->warped);
	if (index)
		buffers[UKE_EVA_DME_REFERENCE_SLOT] = eva_dma_buffer(&first->source);
	buffers[UKE_EVA_DME_FIRST_SOURCE_SLOT] = eva_dma_buffer(&first->source);
	buffers[UKE_EVA_DME_SOURCE_CONTEXT_SLOT] = eva_dma_buffer(&image->context);
	buffers[UKE_EVA_DME_REFERENCE_CONTEXT_SLOT] = eva_dma_buffer(&first->context);
	buffers[UKE_EVA_DME_FRAME_CONFIG_SLOT] = eva_dma_buffer(&pair->config);
	buffers[UKE_EVA_DME_STATS_SLOT] = eva_dma_buffer(&pair->stats);
	return 0;
}

/*
 * Caller holds the fitted EVA power and MMIO lifetimes and serializes
 * publication, PAS and IRQ teardown. PAS auth follows successful return.
 */
int uke_eva_dma_publish(struct uke_eva_dma *queues, void __iomem *registers,
			size_t register_bytes, u64 cookie)
{
	u8 __iomem *base = registers;
	int ret;

	if (!base || register_bytes != EVA_HFI_REG_BYTES || !cookie ||
	    !queues->host || !queues->dsp || !queues->dsp_mapped || !queues->ipcc_mapped ||
	    queues->fw_mapped != ARRAY_SIZE(eva_fw_mappings) || queues->firmware_visible)
		return -EINVAL;
	if (!uke_eva_hfi_iova_in_window(queues->host_iova, UKE_EVA_HOST_BYTES) ||
	    !uke_eva_hfi_iova_in_window(queues->dsp_iova, UKE_EVA_CDSP_BYTES) ||
	    !IS_ALIGNED(queues->host_iova, SZ_4K) ||
	    !IS_ALIGNED(queues->dsp_iova, SZ_1M))
		return -ERANGE;

	ret = uke_eva_hfi_init_queues(queues->host, UKE_EVA_HOST_BYTES,
				      queues->host_iova, cookie, false);
	if (ret)
		return ret;
	ret = uke_eva_hfi_init_queues(queues->dsp, UKE_EVA_CDSP_BYTES,
				      queues->dsp_iova, cookie, true);
	if (ret)
		return ret;

	dma_wmb();
	queues->firmware_visible = true;
	writel((u32)queues->host_iova, base + EVA_HFI_UC_REGION_ADDR);
	writel(UKE_EVA_HOST_BYTES, base + EVA_HFI_UC_REGION_SIZE);
	writel((u32)queues->host_iova, base + EVA_HFI_QTBL_ADDR);
	writel(1, base + EVA_HFI_QTBL_INFO);
	writel((u32)(queues->host_iova + UKE_EVA_SFR_OFFSET), base + EVA_HFI_SFR_ADDR);
	writel((u32)queues->dsp_iova, base + EVA_HFI_DSP_QTBL_ADDR);
	writel((u32)queues->dsp_iova, base + EVA_HFI_DSP_UC_REGION_ADDR);
	writel(UKE_EVA_CDSP_BYTES, base + EVA_HFI_DSP_UC_REGION_SIZE);
	writel((u32)queues->ipcc_iova, base + EVA_HFI_MMAP_ADDR);
	/* The OEM interrupt-mask read is available with the pre-PAS clocks on. */
	readl(base + EVA_HFI_IRQ_MASK);
	return 0;
}

int uke_eva_dma_prepare(struct uke_eva_dma *queues, struct device *eva,
			struct device *pool_device)
{
	const struct iommu_fwspec *spec = dev_iommu_fwspec_get(eva);
	struct iommu_domain *domain = iommu_get_domain_for_dev(eva);
	struct device_node *pool_node;
	struct reserved_mem *pool;
	phys_addr_t backing;
	u32 ipcc[2];
	int ret;

	if (queues->eva)
		return -EBUSY;
	if (!of_device_is_compatible(eva->of_node, "qcom,sm7675-eva") ||
	    !spec || spec->num_ids != 1 || spec->ids[0] != 0x1920 ||
	    !domain || !dev_dma_iommu(eva) || !iommu_is_dma_domain(domain) ||
	    !domain->geometry.force_aperture ||
	    domain->geometry.aperture_start != UKE_EVA_IOVA_START ||
	    domain->geometry.aperture_end != UKE_EVA_IOVA_END || !dev_is_dma_coherent(eva))
		return -EINVAL;
	if (of_property_count_u32_elems(eva->of_node, "qcom,ipcc-reg") != ARRAY_SIZE(ipcc) ||
	    of_property_read_u32_array(eva->of_node, "qcom,ipcc-reg", ipcc, ARRAY_SIZE(ipcc)) ||
	    ipcc[0] != EVA_IPCC_BASE || ipcc[1] != EVA_IPCC_SIZE)
		return -EINVAL;
	if (pool_device->parent != eva || device_iommu_mapped(pool_device) ||
	    dev_dma_iommu(pool_device) || pool_device->cma_area ||
	    !dev_is_dma_coherent(pool_device) ||
	    !of_device_is_compatible(pool_device->of_node, "qcom,msm-cvp,mem-cdsp"))
		return -EINVAL;

	pool_node = of_parse_phandle(pool_device->of_node, "memory-region", 0);
	if (!pool_node)
		return -EINVAL;
	pool = of_reserved_mem_lookup(pool_node);
	of_node_put(pool_node);
	if (!pool || !pool->priv || pool->size != EVA_POOL_SIZE ||
	    !IS_ALIGNED(pool->base, EVA_POOL_SIZE) || pool->base > U32_MAX - (EVA_POOL_SIZE - 1))
		return -EINVAL;

	ret = dma_set_mask_and_coherent(eva, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	ret = dma_set_mask_and_coherent(pool_device, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	ret = of_reserved_mem_device_init_by_idx(pool_device, pool_device->of_node, 0);
	if (ret)
		return ret;

	queues->eva = eva;
	queues->pool_device = pool_device;
	queues->pool_attached = true;
	if (pool_device->cma_area != pool->priv) {
		ret = -EINVAL;
		goto release;
	}

	queues->host = dma_alloc_coherent(eva, UKE_EVA_HOST_BYTES, &queues->host_iova, GFP_KERNEL);
	if (!queues->host) {
		ret = -ENOMEM;
		goto release;
	}
	if (!uke_eva_hfi_iova_in_window(queues->host_iova, UKE_EVA_HOST_BYTES) ||
	    !IS_ALIGNED(queues->host_iova, SZ_4K)) {
		ret = -ERANGE;
		goto release;
	}

	queues->dsp = dma_alloc_coherent(pool_device, UKE_EVA_CDSP_BYTES,
					 &queues->backing_dma, GFP_KERNEL);
	if (!queues->dsp) {
		ret = -ENOMEM;
		goto release;
	}
	ret = dma_get_sgtable(pool_device, &queues->backing, queues->dsp,
			      queues->backing_dma, UKE_EVA_CDSP_BYTES);
	if (ret)
		goto release;
	queues->backing_valid = true;
	if (queues->backing.orig_nents != 1 || !queues->backing.sgl ||
	    queues->backing.sgl->length != UKE_EVA_CDSP_BYTES) {
		ret = -EINVAL;
		goto release;
	}
	backing = sg_phys(queues->backing.sgl);
	if (backing < pool->base || backing - pool->base > pool->size - UKE_EVA_CDSP_BYTES) {
		ret = -ERANGE;
		goto release;
	}
	ret = dma_map_sgtable(eva, &queues->backing, DMA_BIDIRECTIONAL, 0);
	if (ret)
		goto release;
	queues->dsp_mapped = true;
	queues->dsp_iova = sg_dma_address(queues->backing.sgl);
	if (queues->backing.nents != 1 ||
	    sg_dma_len(queues->backing.sgl) != UKE_EVA_CDSP_BYTES ||
	    !uke_eva_hfi_iova_in_window(queues->dsp_iova, UKE_EVA_CDSP_BYTES) ||
	    !IS_ALIGNED(queues->dsp_iova, SZ_1M) ||
	    dma_need_sync(eva, queues->dsp_iova)) {
		ret = -ERANGE;
		goto release;
	}

	/* The fitted cvp_hlos stream accesses this device resource directly. */
	queues->ipcc_iova = dma_map_resource(eva, ipcc[0], ipcc[1], DMA_BIDIRECTIONAL, 0);
	if (dma_mapping_error(eva, queues->ipcc_iova)) {
		ret = -EIO;
		goto release;
	}
	queues->ipcc_mapped = true;
	if (!uke_eva_hfi_iova_in_window(queues->ipcc_iova, EVA_IPCC_SIZE) ||
	    !IS_ALIGNED(queues->ipcc_iova, SZ_4K)) {
		ret = -ERANGE;
		goto release;
	}

	ret = eva_dma_map_firmware(queues, domain);
	if (ret)
		goto release;

	return 0;

release:
	return uke_eva_dma_release(queues, false) ?: ret;
}
