/* SPDX-License-Identifier: GPL-2.0-only */
#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interconnect.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/of.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>

#include "uke-eva-pas.h"
#include "uke-eva-dma.h"
#include "uke-eva-power.h"
#include "uke-eva-vpu5.h"

#define EVA_CFG_AVG_KBPS	1000
#define EVA_MEMORY_AVG_KBPS	6533000
#define EVA_CORE_RATE		280000000UL
#define EVA_CORE_SRC_RATE	(3 * EVA_CORE_RATE)

#define EVA_CFG_VOTE		BIT(0)
#define EVA_MEMORY_VOTE		BIT(1)
#define EVA_ENGINE_DOMAIN	BIT(2)
#define EVA_BUS_RESET		BIT(3)
#define EVA_ENGINE_RESET	BIT(4)
#define EVA_IFACE_CLOCK		BIT(5)
#define EVA_ENGINE_CLOCK	BIT(6)
#define EVA_CORE_DOMAIN		BIT(7)
#define EVA_EXECUTION_CLOCKS	BIT(8)
#define EVA_AON_NOC_SW_RESET	0x0e001c
#define EVA_AON_NOC_CLK		0x0e0024
#define EVA_AON_WRAPPER_SPARE	0x0e0028
#define EVA_AON_XO_BUSY		BIT(1)
#define EVA_AON_XO_MASK		BIT(0)
#define EVA_AON_XO_TIMEOUT_US	100000

static const char *const eva_domain_names[] = { "engine", "core" };
static const struct dev_pm_domain_attach_data eva_domains = {
	.pd_names = eva_domain_names,
	.num_pd_names = ARRAY_SIZE(eva_domain_names),
	.pd_flags = PD_FLAG_NO_DEV_LINK,
};

int uke_eva_power_get(struct device *dev, struct uke_eva_power *power)
{
	int ret;

	if (of_count_phandle_with_args(dev->of_node, "power-domains", "#power-domain-cells") !=
	    ARRAY_SIZE(eva_domain_names))
		return -EINVAL;

	power->controller[0].id = "iface";
	power->controller[1].id = "engine";
	power->execution[0].id = "core-src";
	power->execution[1].id = "core";
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(power->controller), power->controller);
	if (ret)
		return ret;
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(power->execution), power->execution);
	if (ret)
		return ret;

	power->bus_reset = devm_reset_control_get_exclusive(dev, "bus");
	if (IS_ERR(power->bus_reset))
		return PTR_ERR(power->bus_reset);
	power->engine_reset = devm_reset_control_get_exclusive(dev, "engine");
	if (IS_ERR(power->engine_reset))
		return PTR_ERR(power->engine_reset);
	power->xo = devm_reset_control_get_exclusive_released(dev, "xo");
	if (IS_ERR(power->xo))
		return PTR_ERR(power->xo);

	power->config_path = devm_of_icc_get(dev, "cpu-cfg");
	if (IS_ERR_OR_NULL(power->config_path))
		return power->config_path ? PTR_ERR(power->config_path) : -ENODEV;
	power->memory_path = devm_of_icc_get(dev, "eva-mem");
	if (IS_ERR_OR_NULL(power->memory_path))
		return power->memory_path ? PTR_ERR(power->memory_path) : -ENODEV;

	ret = devm_pm_domain_attach_list(dev, &eva_domains, &power->domains);
	if (ret < 0)
		return ret;
	if (ret != ARRAY_SIZE(eva_domain_names))
		return -ENODEV;

	power->dev = dev;
	return 0;
}

static int eva_deassert(struct uke_eva_power *power, struct reset_control *rst,
			unsigned long bit)
{
	int ret;

	if (!(power->owned & bit))
		return 0;
	ret = reset_control_deassert(rst);
	if (!ret)
		power->owned &= ~bit;
	return ret;
}

static int eva_put_domain(struct uke_eva_power *power, unsigned int index,
			  unsigned long bit)
{
	int ret;

	if (!(power->owned & bit))
		return 0;
	/* A failing runtime put also consumes its reference. */
	power->owned &= ~bit;
	ret = pm_runtime_put_sync_suspend(power->domains->pd_devs[index]);
	if (ret < 0) {
		power->domain_error = ret;
		return ret;
	}
	return 0;
}

static int eva_drop_vote(struct uke_eva_power *power, struct icc_path *path,
			 unsigned long bit)
{
	int ret;

	if (!(power->owned & bit))
		return 0;
	ret = icc_set_bw(path, 0, 0);
	if (!ret)
		power->owned &= ~bit;
	return ret;
}

static int eva_stop_core(struct uke_eva_power *power)
{
	int ret;

	ret = eva_put_domain(power, 1, EVA_CORE_DOMAIN);
	if (ret)
		return ret;
	if (power->owned & EVA_EXECUTION_CLOCKS) {
		clk_bulk_disable_unprepare(ARRAY_SIZE(power->execution), power->execution);
		power->owned &= ~EVA_EXECUTION_CLOCKS;
	}
	return 0;
}

int uke_eva_power_off(struct uke_eva_power *power)
{
	int ret;

	if (power->domain_error)
		return power->domain_error;
	if (power->powered && power->stop_phase != UKE_EVA_STOP_SUPPLIERS)
		return -EBUSY;
	ret = eva_stop_core(power);
	if (ret)
		return ret;
	if (power->owned & EVA_ENGINE_CLOCK) {
		clk_disable_unprepare(power->controller[1].clk);
		power->owned &= ~EVA_ENGINE_CLOCK;
	}
	ret = eva_deassert(power, power->bus_reset, EVA_BUS_RESET);
	if (ret)
		return ret;
	ret = eva_deassert(power, power->engine_reset, EVA_ENGINE_RESET);
	if (ret)
		return ret;
	ret = eva_put_domain(power, 0, EVA_ENGINE_DOMAIN);
	if (ret)
		return ret;
	if (power->owned & EVA_IFACE_CLOCK) {
		clk_disable_unprepare(power->controller[0].clk);
		power->owned &= ~EVA_IFACE_CLOCK;
	}
	ret = eva_drop_vote(power, power->memory_path, EVA_MEMORY_VOTE);
	if (ret)
		return ret;
	ret = eva_drop_vote(power, power->config_path, EVA_CFG_VOTE);
	if (!ret) {
		power->powered = false;
		power->stop_phase = UKE_EVA_STOP_PREPARE;
	}
	return ret;
}

static int eva_shutdown_engine(struct uke_eva_power *power, struct uke_eva_vpu5 *link)
{
	u8 __iomem *base = link->regs;
	u32 status;
	int ret;

	switch (power->stop_phase) {
	case UKE_EVA_STOP_PREPARE:
		ret = eva_stop_core(power);
		if (ret)
			return ret;
		ret = uke_eva_vpu5_prepare_engine_stop(link);
		if (ret)
			return ret;
		clk_disable_unprepare(power->controller[1].clk);
		power->owned &= ~EVA_ENGINE_CLOCK;
		power->stop_phase = UKE_EVA_STOP_BUS_ASSERT;
		fallthrough;
	case UKE_EVA_STOP_BUS_ASSERT:
		power->owned |= EVA_BUS_RESET;
		ret = reset_control_assert(power->bus_reset);
		if (ret)
			return ret;
		power->stop_phase = UKE_EVA_STOP_ENGINE_ASSERT;
		fallthrough;
	case UKE_EVA_STOP_ENGINE_ASSERT:
		power->owned |= EVA_ENGINE_RESET;
		ret = reset_control_assert(power->engine_reset);
		if (ret)
			return ret;
		usleep_range(1000, 1050);
		power->stop_phase = UKE_EVA_STOP_BUS_RELEASE;
		fallthrough;
	case UKE_EVA_STOP_BUS_RELEASE:
		ret = eva_deassert(power, power->bus_reset, EVA_BUS_RESET);
		if (ret)
			return ret;
		power->stop_phase = UKE_EVA_STOP_ENGINE_RELEASE;
		fallthrough;
	case UKE_EVA_STOP_ENGINE_RELEASE:
		ret = eva_deassert(power, power->engine_reset, EVA_ENGINE_RESET);
		if (ret)
			return ret;
		power->stop_phase = UKE_EVA_STOP_AON_PREPARE;
		fallthrough;
	case UKE_EVA_STOP_AON_PREPARE:
		ret = readl_poll_timeout(base + EVA_AON_WRAPPER_SPARE, status,
					 !(status & EVA_AON_XO_BUSY), 50, EVA_AON_XO_TIMEOUT_US);
		if (ret)
			return ret;
		writel(1, base + EVA_AON_NOC_CLK);
		writel(1, base + EVA_AON_NOC_SW_RESET);
		writel(EVA_AON_XO_MASK, base + EVA_AON_WRAPPER_SPARE);
		readl(base + EVA_AON_WRAPPER_SPARE);
		power->stop_phase = UKE_EVA_STOP_XO_ASSERT;
		fallthrough;
	case UKE_EVA_STOP_XO_ASSERT:
		ret = reset_control_assert(power->xo);
		if (ret)
			return ret;
		writel(0, base + EVA_AON_NOC_SW_RESET);
		readl(base + EVA_AON_NOC_SW_RESET);
		usleep_range(80, 100);
		power->stop_phase = UKE_EVA_STOP_XO_RELEASE;
		fallthrough;
	case UKE_EVA_STOP_XO_RELEASE:
		ret = reset_control_deassert(power->xo);
		if (ret)
			return ret;
		writel(0, base + EVA_AON_WRAPPER_SPARE);
		writel(0, base + EVA_AON_NOC_CLK);
		readl(base + EVA_AON_NOC_CLK);
		usleep_range(400, 500);
		power->stop_phase = UKE_EVA_STOP_SUPPLIERS;
		fallthrough;
	case UKE_EVA_STOP_SUPPLIERS:
		return 0;
	}

	return -EINVAL;
}

static bool eva_keeps_xo(const struct uke_eva_power *power)
{
	return power->stop_phase == UKE_EVA_STOP_XO_ASSERT ||
	       power->stop_phase == UKE_EVA_STOP_XO_RELEASE;
}

int uke_eva_power_shutdown(struct uke_eva_power *power, struct uke_eva_vpu5 *link)
{
	int ret;

	if (power->domain_error)
		return power->domain_error;
	if (!power->powered)
		return uke_eva_power_off(power);
	if (!link || link->irqs_armed || link->unmasked ||
	    link->pas->phase != UKE_EVA_PAS_READY || link->queues->firmware_visible)
		return -EBUSY;

	if (power->stop_phase != UKE_EVA_STOP_SUPPLIERS) {
		if (!eva_keeps_xo(power)) {
			ret = reset_control_acquire(power->xo);
			if (ret)
				return ret;
		}
		ret = eva_shutdown_engine(power, link);
		/* Keep the shared line owned if its transition was refused. */
		if (!eva_keeps_xo(power))
			reset_control_release(power->xo);
		if (ret)
			return ret;
	}

	return uke_eva_power_off(power);
}

int uke_eva_power_on(struct uke_eva_power *power, const struct uke_eva_pas *pas)
{
	int ret, unwind;

	if (!power->dev || !pas->image || pas->phase != UKE_EVA_PAS_READY)
		return -EINVAL;
	if (power->domain_error)
		return power->domain_error;
	if (power->owned)
		return -EBUSY;

	/* The fitted boot votes are average bandwidth, in the ICC unit kB/s. */
	power->owned |= EVA_CFG_VOTE;
	ret = icc_set_bw(power->config_path, EVA_CFG_AVG_KBPS, 0);
	if (ret)
		goto unwind;
	power->owned |= EVA_MEMORY_VOTE;
	ret = icc_set_bw(power->memory_path, EVA_MEMORY_AVG_KBPS, 0);
	if (ret)
		goto unwind;

	ret = pm_runtime_resume_and_get(power->domains->pd_devs[0]);
	if (ret)
		goto unwind;
	power->owned |= EVA_ENGINE_DOMAIN;

	/* The provider owns the always-on sleep clock. */
	power->owned |= EVA_BUS_RESET;
	ret = reset_control_assert(power->bus_reset);
	if (ret)
		goto unwind;
	power->owned |= EVA_ENGINE_RESET;
	ret = reset_control_assert(power->engine_reset);
	if (ret)
		goto unwind;
	usleep_range(300, 400);
	ret = eva_deassert(power, power->bus_reset, EVA_BUS_RESET);
	if (ret)
		goto unwind;
	ret = eva_deassert(power, power->engine_reset, EVA_ENGINE_RESET);
	if (ret)
		goto unwind;
	ret = clk_bulk_prepare_enable(ARRAY_SIZE(power->controller), power->controller);
	if (ret)
		goto unwind;
	power->owned |= EVA_IFACE_CLOCK | EVA_ENGINE_CLOCK;

	ret = pm_runtime_resume_and_get(power->domains->pd_devs[1]);
	if (ret)
		goto unwind;
	power->owned |= EVA_CORE_DOMAIN;
	ret = clk_bulk_prepare_enable(ARRAY_SIZE(power->execution), power->execution);
	if (ret)
		goto unwind;
	power->owned |= EVA_EXECUTION_CLOCKS;
	ret = clk_set_rate(power->execution[0].clk, EVA_CORE_SRC_RATE);
	if (!ret && (clk_get_rate(power->execution[0].clk) != EVA_CORE_SRC_RATE ||
		     clk_get_rate(power->execution[1].clk) != EVA_CORE_RATE))
		ret = -ERANGE;
	if (!ret) {
		power->powered = true;
		return 0;
	}

unwind:
	unwind = uke_eva_power_off(power);
	if (unwind)
		dev_err(power->dev, "EVA power rollback failed: %d\n", unwind);
	return ret;
}
