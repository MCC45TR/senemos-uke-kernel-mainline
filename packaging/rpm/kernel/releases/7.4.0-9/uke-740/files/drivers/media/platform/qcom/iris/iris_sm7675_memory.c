// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc.
 * Iris33 mmap ABI: OnePlus SM7675 1138e00f, venus_hfi_queue.c.
 * Regions cross-checked against Uke OS3.0.304.0 msm_video.ko, SHA256
 * 2976535e5523521d953bdc762fc446e02bd5b564b28db34789d066b6070406df.
 */
#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/qcom-uke-video.h>
#include <linux/reset.h>
#include <linux/slab.h>

#include "iris_core.h"
#include "iris_vpu_common.h"
#include "iris_vpu_register_defines.h"

struct iris_fw_memory {
	struct iommu_domain *domain;
	void *mmap;
	dma_addr_t mmap_dma;
	u32 mapped;
	u32 power;
	u32 off_step;
	int power_error;
};

static const struct {
	phys_addr_t physical;
	u32 iova;
	u32 payload_index;
} sm7675_fw_regions[] = {
	{ 0x0aae0000, 0xffae0000, 11 },
	{ 0x00508000, 0xffadf000, 19 },
	{ 0x17421000, 0xffade000, 21 },
};

int iris_sm7675_fw_memory_deinit(struct iris_core *core)
{
	struct iris_fw_memory *memory = core->fw_memory;
	int i;

	if (!memory)
		return 0;
	if (memory->power || memory->off_step || memory->power_error)
		return -EBUSY;

	for (i = ARRAY_SIZE(sm7675_fw_regions) - 1; i >= 0; i--) {
		if (!(memory->mapped & BIT(i)))
			continue;
		if (iommu_unmap(memory->domain, sm7675_fw_regions[i].iova, SZ_4K) != SZ_4K) {
			dev_err(core->dev, "firmware region %d unmap incomplete\n", i);
			continue;
		}
		memory->mapped &= ~BIT(i);
	}
	/* Keep ownership for a later cleanup attempt if an unmap was incomplete. */
	if (memory->mapped)
		return -EIO;

	if (memory->mmap)
		dma_free_coherent(core->dev, SZ_4K, memory->mmap, memory->mmap_dma);
	kfree(memory);
	core->fw_memory = NULL;

	return 0;
}

int iris_sm7675_fw_memory_init(struct iris_core *core)
{
	struct iris_fw_memory *memory;
	u32 *payload;
	unsigned int i;
	int ret;

	if (core->fw_memory)
		return -EBUSY;
	if (core->iris_platform_data->dma_mask >= sm7675_fw_regions[2].iova)
		return -EINVAL;
	memory = kzalloc(sizeof(*memory), GFP_KERNEL);
	if (!memory)
		return -ENOMEM;
	memory->domain = iommu_get_domain_for_dev(core->dev);
	if (!memory->domain) {
		kfree(memory);
		return -ENODEV;
	}
	core->fw_memory = memory;

	/* MMIO IOVAs are above the platform DMA allocation mask and cannot alias it. */
	for (i = 0; i < ARRAY_SIZE(sm7675_fw_regions); i++) {
		ret = iommu_map(memory->domain, sm7675_fw_regions[i].iova,
				sm7675_fw_regions[i].physical, SZ_4K,
				IOMMU_READ | IOMMU_WRITE | IOMMU_MMIO, GFP_KERNEL);
		if (ret)
			goto error;
		memory->mapped |= BIT(i);
	}

	memory->mmap = dma_alloc_coherent(core->dev, SZ_4K, &memory->mmap_dma, GFP_KERNEL);
	if (!memory->mmap) {
		ret = -ENOMEM;
		goto error;
	}
	if (upper_32_bits(memory->mmap_dma) || !IS_ALIGNED(memory->mmap_dma, SZ_4K) ||
	    memory->mmap_dma < memory->domain->geometry.aperture_start ||
	    memory->mmap_dma > core->iris_platform_data->dma_mask ||
	    core->iris_platform_data->dma_mask - memory->mmap_dma < SZ_4K - 1) {
		ret = -ERANGE;
		goto error;
	}

	payload = memory->mmap;
	memset(payload, 0, SZ_4K);
	payload[0] = 1;
	for (i = 0; i < ARRAY_SIZE(sm7675_fw_regions); i++) {
		payload[sm7675_fw_regions[i].payload_index] = sm7675_fw_regions[i].iova;
		payload[sm7675_fw_regions[i].payload_index + 1] = SZ_4K;
	}

	return 0;

error:
	iris_sm7675_fw_memory_deinit(core);
	return ret;
}

int iris_sm7675_program_bootup_registers(struct iris_core *core)
{
	struct iris_fw_memory *memory = core->fw_memory;

	if (!memory || !memory->mmap || memory->mapped != GENMASK(2, 0))
		return -EINVAL;

	dma_wmb();
	writel(lower_32_bits(memory->mmap_dma), core->reg_base + 0xa0060);
	writel(0xffade000, core->reg_base + 0xa0024);
	writel(0x3000, core->reg_base + 0xa0028);

	return 0;
}

/* Native PM references and the OEM reset transaction have different lifetimes. */
#define SM7675_CTRL_PD BIT(0)
#define SM7675_HW_PD BIT(1)
#define SM7675_AXI_CLK BIT(2)
#define SM7675_CTRL_CLK BIT(3)
#define SM7675_HW_CLK BIT(4)
#define SM7675_BUS_RESET BIT(5)
#define SM7675_CORE_RESET BIT(6)

#define SM7675_NOC_RESET (AON_BASE_OFFS + 0x18)
#define SM7675_NOC_CLOCK (AON_BASE_OFFS + 0x20)
#define SM7675_AON_SPARE (AON_BASE_OFFS + 0x28)

enum sm7675_reset { SM7675_BUS, SM7675_CORE, SM7675_VCODEC };
enum sm7675_off_step {
	SM7675_OFF_HW,
	SM7675_OFF_CPU,
	SM7675_OFF_BUS_ASSERT,
	SM7675_OFF_VCODEC_ASSERT,
	SM7675_OFF_RETAIN,
	SM7675_OFF_CORE_ASSERT,
	SM7675_OFF_VCODEC_DEASSERT,
	SM7675_OFF_BUS_DEASSERT,
	SM7675_OFF_CORE_DEASSERT,
	SM7675_OFF_NOC,
	SM7675_OFF_XO_ASSERT,
	SM7675_OFF_XO_DEASSERT,
	SM7675_OFF_CLOCKS,
	SM7675_OFF_RELEASE,
};

int iris_sm7675_power_on_controller(struct iris_core *core)
{
	struct iris_fw_memory *memory = core->fw_memory;
	int ret;

	if (!memory || memory->power || memory->off_step || memory->power_error)
		return -EBUSY;
	ret = iris_enable_power_domains(core, core->pmdomain_tbl->pd_devs[IRIS_CTRL_POWER_DOMAIN]);
	if (ret < 0)
		return ret;
	memory->power |= SM7675_CTRL_PD;
	/* Keep possible asserted state even if the reset readback fails. */
	memory->power |= SM7675_BUS_RESET;
	ret = reset_control_assert(core->resets[SM7675_BUS].rstc);
	if (ret)
		return ret;
	memory->power |= SM7675_CORE_RESET;
	ret = reset_control_assert(core->resets[SM7675_CORE].rstc);
	if (ret)
		return ret;
	usleep_range(1000, 1100);
	ret = reset_control_deassert(core->resets[SM7675_BUS].rstc);
	if (ret)
		return ret;
	memory->power &= ~SM7675_BUS_RESET;
	ret = reset_control_deassert(core->resets[SM7675_CORE].rstc);
	if (ret)
		return ret;
	memory->power &= ~SM7675_CORE_RESET;
	ret = iris_prepare_enable_clock(core, IRIS_AXI_CLK);
	if (ret)
		return ret;
	memory->power |= SM7675_AXI_CLK;
	ret = iris_prepare_enable_clock(core, IRIS_CTRL_CLK);
	if (!ret)
		memory->power |= SM7675_CTRL_CLK;
	return ret;
}

int iris_sm7675_power_on_hw(struct iris_core *core)
{
	struct iris_fw_memory *memory = core->fw_memory;
	int ret;

	ret = iris_enable_power_domains(core, core->pmdomain_tbl->pd_devs[IRIS_HW_POWER_DOMAIN]);
	if (ret < 0)
		return ret;
	memory->power |= SM7675_HW_PD;
	ret = iris_prepare_enable_clock(core, IRIS_HW_CLK);
	if (!ret)
		memory->power |= SM7675_HW_CLK;
	return ret;
}

static int iris_sm7675_put_domain(struct iris_core *core, u32 flag, unsigned int id)
{
	struct iris_fw_memory *memory = core->fw_memory;
	int ret;

	if (!(memory->power & flag))
		return 0;
	/* put_sync consumes the reference even on error; never put it twice. */
	memory->power &= ~flag;
	ret = pm_runtime_put_sync(core->pmdomain_tbl->pd_devs[id]);
	if (ret < 0)
		memory->power_error = ret;
	return ret < 0 ? ret : 0;
}

int iris_sm7675_power_off(struct iris_core *core)
{
	struct iris_fw_memory *memory = core->fw_memory;
	u32 value;
	int ret;

	if (!memory)
		return 0;
	if (memory->power_error)
		return memory->power_error;
	/* Startup failed before the controller clock became accessible. */
	if (!(memory->power & SM7675_CTRL_CLK)) {
		if (memory->power & SM7675_CORE_RESET) {
			ret = reset_control_deassert(core->resets[SM7675_CORE].rstc);
			if (ret)
				return ret;
			memory->power &= ~SM7675_CORE_RESET;
		}
		if (memory->power & SM7675_BUS_RESET) {
			ret = reset_control_deassert(core->resets[SM7675_BUS].rstc);
			if (ret)
				return ret;
			memory->power &= ~SM7675_BUS_RESET;
		}
		goto release;
	}

	/* Resume at the failed step; do not poll the CPU while its reset is held. */
	switch (memory->off_step) {
	case SM7675_OFF_HW:
		if (memory->power & SM7675_HW_PD) {
			ret = dev_pm_genpd_set_hwmode(core->pmdomain_tbl->pd_devs[IRIS_HW_POWER_DOMAIN],
						    false);
			if (ret)
				return ret;
			if ((memory->power & SM7675_HW_CLK) && !iris_vpu3x_hw_power_collapsed(core)) {
				ret = iris_vpu33_2p_quiesce(core);
				if (ret)
					return ret;
			}
			ret = iris_sm7675_put_domain(core, SM7675_HW_PD, IRIS_HW_POWER_DOMAIN);
			if (ret)
				return ret;
		}
		memory->off_step = SM7675_OFF_CPU;
		fallthrough;
	case SM7675_OFF_CPU:
		writel(MSK_SIGNAL_FROM_TENSILICA | MSK_CORE_POWER_ON,
		       core->reg_base + CPU_CS_X2RPMH);
		value = readl(core->reg_base + WRAPPER_IRIS_CPU_NOC_LPI_CONTROL);
		writel(value | BIT(0), core->reg_base + WRAPPER_IRIS_CPU_NOC_LPI_CONTROL);
		ret = readl_poll_timeout(core->reg_base + WRAPPER_IRIS_CPU_NOC_LPI_STATUS,
					value, value & BIT(0), 200, 2000);
		if (ret)
			return ret;
		writel(0, core->reg_base + WRAPPER_DEBUG_BRIDGE_LPI_CONTROL);
		ret = readl_poll_timeout(core->reg_base + WRAPPER_DEBUG_BRIDGE_LPI_STATUS,
					value, value == 0, 200, 2000);
		if (ret)
			return ret;
		writel(CTL_AXI_CLK_HALT | CTL_CLK_HALT,
		       core->reg_base + WRAPPER_TZ_CTL_AXI_CLOCK_CONFIG);
		writel(RESET_HIGH, core->reg_base + WRAPPER_TZ_QNS4PDXFIFO_RESET);
		writel(0, core->reg_base + WRAPPER_TZ_QNS4PDXFIFO_RESET);
		writel(0, core->reg_base + WRAPPER_TZ_CTL_AXI_CLOCK_CONFIG);
		memory->off_step = SM7675_OFF_BUS_ASSERT;
		fallthrough;
	case SM7675_OFF_BUS_ASSERT:
		ret = reset_control_assert(core->resets[SM7675_BUS].rstc);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_VCODEC_ASSERT;
		fallthrough;
	case SM7675_OFF_VCODEC_ASSERT:
		ret = reset_control_assert(core->resets[SM7675_VCODEC].rstc);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_RETAIN;
		fallthrough;
	case SM7675_OFF_RETAIN:
		ret = qcom_uke_videocc_set_retention(core->dev, true);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_CORE_ASSERT;
		fallthrough;
	case SM7675_OFF_CORE_ASSERT:
		ret = reset_control_assert(core->resets[SM7675_CORE].rstc);
		if (ret)
			return ret;
		usleep_range(400, 500);
		memory->off_step = SM7675_OFF_VCODEC_DEASSERT;
		fallthrough;
	case SM7675_OFF_VCODEC_DEASSERT:
		ret = reset_control_deassert(core->resets[SM7675_VCODEC].rstc);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_BUS_DEASSERT;
		fallthrough;
	case SM7675_OFF_BUS_DEASSERT:
		ret = reset_control_deassert(core->resets[SM7675_BUS].rstc);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_CORE_DEASSERT;
		fallthrough;
	case SM7675_OFF_CORE_DEASSERT:
		ret = reset_control_deassert(core->resets[SM7675_CORE].rstc);
		if (ret)
			return ret;
		memory->off_step = SM7675_OFF_NOC;
		fallthrough;
	case SM7675_OFF_NOC:
		ret = reset_control_acquire(core->controller_resets[0].rstc);
		if (ret)
			return ret;
		value = readl(core->reg_base + SM7675_NOC_CLOCK);
		writel(value | BIT(0), core->reg_base + SM7675_NOC_CLOCK);
		value = readl(core->reg_base + SM7675_NOC_RESET);
		writel(value | BIT(0), core->reg_base + SM7675_NOC_RESET);
		ret = readl_poll_timeout(core->reg_base + SM7675_AON_SPARE,
					value, !(value & BIT(0)), 1000, 50000);
		if (ret) {
			reset_control_release(core->controller_resets[0].rstc);
			return ret;
		}
		writel(value | BIT(1), core->reg_base + SM7675_AON_SPARE);
		memory->off_step = SM7675_OFF_XO_ASSERT;
		fallthrough;
	case SM7675_OFF_XO_ASSERT:
		/* Retain the lease and handshake bit until deassertion succeeds. */
		ret = reset_control_assert(core->controller_resets[0].rstc);
		if (ret)
			return ret;
		value = readl(core->reg_base + SM7675_NOC_RESET);
		writel(value & ~BIT(0), core->reg_base + SM7675_NOC_RESET);
		usleep_range(80, 100);
		memory->off_step = SM7675_OFF_XO_DEASSERT;
		fallthrough;
	case SM7675_OFF_XO_DEASSERT:
		ret = reset_control_deassert(core->controller_resets[0].rstc);
		if (ret)
			return ret;
		value = readl(core->reg_base + SM7675_AON_SPARE);
		writel(value & ~BIT(1), core->reg_base + SM7675_AON_SPARE);
		value = readl(core->reg_base + SM7675_NOC_CLOCK);
		writel(value & ~BIT(0), core->reg_base + SM7675_NOC_CLOCK);
		/* Drain the posted NoC write before giving the peer the lease. */
		readl(core->reg_base + SM7675_NOC_CLOCK);
		reset_control_release(core->controller_resets[0].rstc);
		memory->off_step = SM7675_OFF_CLOCKS;
		fallthrough;
	case SM7675_OFF_CLOCKS:
		if (memory->power & SM7675_HW_CLK) {
			ret = iris_disable_unprepare_clock(core, IRIS_HW_CLK);
			if (ret)
				return ret;
			memory->power &= ~SM7675_HW_CLK;
		}
		ret = qcom_uke_videocc_set_retention(core->dev, false);
		if (ret)
			return ret;
		ret = iris_disable_unprepare_clock(core, IRIS_CTRL_CLK);
		if (ret)
			return ret;
		memory->power &= ~SM7675_CTRL_CLK;
		memory->off_step = SM7675_OFF_RELEASE;
		fallthrough;
	case SM7675_OFF_RELEASE:
		break;
	default:
		return -EINVAL;
	}
release:
	ret = iris_sm7675_put_domain(core, SM7675_CTRL_PD, IRIS_CTRL_POWER_DOMAIN);
	if (ret)
		return ret;
	if (memory->power & SM7675_AXI_CLK) {
		ret = iris_disable_unprepare_clock(core, IRIS_AXI_CLK);
		if (ret)
			return ret;
		memory->power &= ~SM7675_AXI_CLK;
	}
	memory->off_step = SM7675_OFF_HW;
	return 0;
}
