// SPDX-License-Identifier: GPL-2.0-only

#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/interconnect.h>
#include <linux/io.h>
#include <linux/iommu-dma.h>
#include <linux/iommu.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>

#include "camss-ife860-caf.h"
#include "camss-ife860-lsc.h"
#include "camss-ife860-rt-cdm-fifo.h"
#include "camss-ife860-rt-cdm.h"

#define RT_CDM_IOVA_FIRST	0x00100000
#define RT_CDM_IOVA_LAST	0xffefffff
#define RT_CDM_ENGINES		3
#define RT_CDM_IFE0_BASE	0x0ac25000
#define RT_CDM_IFE_STRIDE	0x1000
#define RT_CDM_REG_SIZE		0x580
#define RT_CDM_VERSION_2_1	0x20010000
/* OEM CPAS LOWSVS D1 AHB vote and minimum nonzero MNOC vote. */
#define RT_CDM_AHB_PEAK_KBPS	76800
#define RT_CDM_MNOC_MIN_BPS	(2048 * 1024)

static struct platform_driver ife860_rt_cdm_driver;

struct ife860_rt_cdm {
	struct clk *ahb_clk;
	struct icc_bulk_data paths[2];
	struct ife860_cdm_fifo engines[RT_CDM_ENGINES];
	/* Serializes command submissions and retained DMA ownership. */
	struct mutex transfer_lock;
	struct ife860_rt_cdm_request *retained;
	unsigned int retained_ife;
	bool inflight;
};

struct ife860_rt_cdm_payload {
	struct ife860_lsc_cdm_request fifo;
	__le32 dmi[IFE860_LSC_DMI_WORDS];
	struct ife860_lsc_enable_request enable;
};

struct ife860_rt_cdm_request {
	struct device *supplier;
	void *payload;
	dma_addr_t iova;
	size_t size;
};

struct ife860_rt_cdm_caf_payload {
	struct ife860_caf_request fifo;
	__le32 dmi[2][IFE860_CAF_DMI_WORDS];
	struct ife860_caf_enable_request enable;
};

struct ife860_rt_cdm_step {
	enum ife860_cdm_stage stage;
	unsigned int commands;
	unsigned int inline_irq;
	unsigned int words;
};

struct device *camss_ife860_rt_cdm_link(struct device *consumer)
{
	struct device_node *node __free(device_node) = NULL;
	struct platform_device *pdev;
	struct device_link *link;
	struct device *supplier, *result;

	if (!of_property_present(consumer->of_node, "qcom,rt-cdm"))
		return NULL;

	if (of_property_count_u32_elems(consumer->of_node, "qcom,rt-cdm") != 1)
		return ERR_PTR(-EINVAL);

	node = of_parse_phandle(consumer->of_node, "qcom,rt-cdm", 0);
	if (!node || !of_device_is_compatible(node, "qcom,sm7675-camss-rt-cdm"))
		return ERR_PTR(-EINVAL);

	if (!of_device_is_available(node))
		return NULL;

	pdev = of_find_device_by_node(node);
	if (!pdev)
		return ERR_PTR(-EPROBE_DEFER);

	supplier = &pdev->dev;
	link = device_link_add(consumer, supplier, DL_FLAG_AUTOREMOVE_CONSUMER);
	if (!link)
		result = ERR_PTR(-EINVAL);
	else if (READ_ONCE(link->status) != DL_STATE_CONSUMER_PROBE ||
		 READ_ONCE(supplier->driver) != &ife860_rt_cdm_driver.driver)
		result = ERR_PTR(-EPROBE_DEFER);
	else
		/* Pairs with the release in the supplier's probe. */
		result = smp_load_acquire(&supplier->driver_data) ? supplier :
			 ERR_PTR(-EPROBE_DEFER);

	/* The managed link owns the supplier reference on success. */
	put_device(supplier);
	return result;
}
EXPORT_SYMBOL_GPL(camss_ife860_rt_cdm_link);

static struct iommu_domain *rt_cdm_dma_domain(struct device *dev)
{
	struct iommu_domain *domain;

	if (!use_dma_iommu(dev))
		return NULL;

	domain = iommu_get_domain_for_dev(dev);
	if (!domain || !iommu_is_dma_domain(domain) || !domain->geometry.force_aperture ||
	    domain->geometry.aperture_start < RT_CDM_IOVA_FIRST ||
	    dev->bus_dma_limit < domain->geometry.aperture_start ||
	    dev->bus_dma_limit > RT_CDM_IOVA_LAST)
		return NULL;

	return domain;
}

static bool rt_cdm_contains_payload(const struct iommu_domain *domain, struct device *dev,
				    dma_addr_t iova, size_t size)
{
	u64 first = domain->geometry.aperture_start;
	u64 last = min_t(u64, domain->geometry.aperture_end, dev->bus_dma_limit);

	return IS_ALIGNED(iova, sizeof(__le32)) && iova >= first && iova <= last &&
	       size - 1 <= last - iova;
}

static struct ife860_rt_cdm_request *
rt_cdm_alloc_request(struct device *supplier, size_t size)
{
	struct ife860_rt_cdm_request *request;
	const struct iommu_domain *domain;
	int ret;

	if (supplier->driver != &ife860_rt_cdm_driver.driver || !dev_get_drvdata(supplier))
		return ERR_PTR(-ENODEV);

	domain = rt_cdm_dma_domain(supplier);
	if (!domain)
		return ERR_PTR(-ENODEV);

	request = kzalloc_obj(*request);
	if (!request)
		return ERR_PTR(-ENOMEM);

	request->supplier = supplier;
	request->size = size;
	request->payload = dma_alloc_coherent(supplier, size, &request->iova, GFP_KERNEL);
	if (!request->payload) {
		ret = -ENOMEM;
		goto free_request;
	}

	if (!rt_cdm_contains_payload(domain, supplier, request->iova, size)) {
		ret = -ERANGE;
		goto free_payload;
	}

	return request;

free_payload:
	dma_free_coherent(supplier, size, request->payload, request->iova);
free_request:
	kfree(request);
	return ERR_PTR(ret);
}

static void rt_cdm_free_request(struct ife860_rt_cdm_request *request)
{
	dma_free_coherent(request->supplier, request->size, request->payload, request->iova);
	kfree(request);
}

struct ife860_rt_cdm_request *
camss_ife860_rt_cdm_prepare_lsc(struct device *supplier,
				const struct ife860_lsc_tables *tables, const u32 *registers,
				unsigned int ife, unsigned int bank, bool enable,
				unsigned int tag)
{
	struct ife860_rt_cdm_request *request;
	struct ife860_rt_cdm_payload *payload;
	dma_addr_t dmi_iova;
	int ret;

	request = rt_cdm_alloc_request(supplier, sizeof(*payload));
	if (IS_ERR(request))
		return request;

	payload = request->payload;
	dmi_iova = request->iova + offsetof(struct ife860_rt_cdm_payload, dmi);
	ret = camss_ife860_lsc_encode(tables, registers, ife, bank, enable, tag,
				      dmi_iova, payload->dmi, &payload->fifo);
	if (ret) {
		rt_cdm_free_request(request);
		return ERR_PTR(ret);
	}

	return request;
}
EXPORT_SYMBOL_GPL(camss_ife860_rt_cdm_prepare_lsc);

void camss_ife860_rt_cdm_release_lsc(struct ife860_rt_cdm_request *request)
{
	rt_cdm_free_request(request);
}
EXPORT_SYMBOL_GPL(camss_ife860_rt_cdm_release_lsc);

static int rt_cdm_reclaim(struct device *dev, struct ife860_rt_cdm *cdm)
{
	int ret;

	if (!cdm->retained)
		return 0;

	ret = camss_ife860_cdm_fifo_reset(&cdm->engines[cdm->retained_ife], true);
	if (ret)
		return ret;

	rt_cdm_free_request(cdm->retained);
	cdm->retained = NULL;
	WRITE_ONCE(cdm->inflight, false);
	pm_runtime_put(dev);
	module_put(THIS_MODULE);

	return 0;
}

/* Consumes the request and serializes both stages with other ISP uploads. */
static int rt_cdm_transfer(struct device *supplier, struct ife860_rt_cdm *cdm,
			   unsigned int ife, struct ife860_rt_cdm_request *request,
			   const struct ife860_rt_cdm_step *steps, unsigned int count)
{
	struct ife860_cdm_fifo *fifo = &cdm->engines[ife];
	unsigned int i;
	bool powered = false;
	int ret, stop_ret;

	if (!try_module_get(THIS_MODULE)) {
		ret = -ENODEV;
		goto release;
	}

	WRITE_ONCE(cdm->inflight, true);
	ret = pm_runtime_resume_and_get(supplier);
	if (ret < 0)
		goto clear_inflight;
	powered = true;

	ret = camss_ife860_cdm_fifo_reset(fifo, false);
	for (i = 0; !ret && i < count; i++) {
		u32 commands = request->iova + steps[i].commands;
		u32 inline_irq = request->iova + steps[i].inline_irq;

		ret = camss_ife860_cdm_fifo_submit(fifo, commands, inline_irq,
						   steps[i].stage, steps[i].words);
		stop_ret = camss_ife860_cdm_fifo_reset(fifo, true);
		if (stop_ret) {
			/* Preserve the live mapping, power and module until recovery. */
			cdm->retained = request;
			cdm->retained_ife = ife;
			dev_err(supplier, "IFE%u command engine did not drain: %d\n",
				ife, stop_ret);
			ret = stop_ret;
			return ret;
		}
	}

clear_inflight:
	WRITE_ONCE(cdm->inflight, false);
	if (powered)
		pm_runtime_put(supplier);
	module_put(THIS_MODULE);
release:
	rt_cdm_free_request(request);
	return ret;
}

static struct ife860_rt_cdm *rt_cdm_begin(struct device *supplier, unsigned int ife)
{
	struct ife860_rt_cdm *cdm = dev_get_drvdata(supplier);
	int ret;

	if (supplier->driver != &ife860_rt_cdm_driver.driver || !cdm)
		return ERR_PTR(-ENODEV);
	if (ife >= RT_CDM_ENGINES)
		return ERR_PTR(-EINVAL);

	mutex_lock(&cdm->transfer_lock);
	ret = rt_cdm_reclaim(supplier, cdm);
	if (ret) {
		mutex_unlock(&cdm->transfer_lock);
		return ERR_PTR(ret);
	}

	return cdm;
}

int camss_ife860_rt_cdm_upload_lsc(struct device *supplier,
				   const struct ife860_lsc_tables *tables, const u32 *registers,
				   unsigned int ife, unsigned int bank)
{
	static const struct ife860_rt_cdm_step steps[] = {
		{ .stage = IFE860_CDM_LOAD,
		  .commands = offsetof(struct ife860_rt_cdm_payload, fifo.commands),
		  .inline_irq = offsetof(struct ife860_rt_cdm_payload, fifo.inline_irq),
		  .words = IFE860_LSC_CDM_WORDS },
		{ .stage = IFE860_CDM_ENABLE,
		  .commands = offsetof(struct ife860_rt_cdm_payload, enable.commands),
		  .inline_irq = offsetof(struct ife860_rt_cdm_payload, enable.inline_irq),
		  .words = IFE860_LSC_ENABLE_WORDS },
	};
	struct ife860_rt_cdm_request *request;
	struct ife860_rt_cdm_payload *payload;
	struct ife860_rt_cdm *cdm;
	int ret;

	cdm = rt_cdm_begin(supplier, ife);
	if (IS_ERR(cdm))
		return PTR_ERR(cdm);

	request = camss_ife860_rt_cdm_prepare_lsc(supplier, tables, registers, ife, bank,
						  false, IFE860_CDM_LOAD);
	if (IS_ERR(request)) {
		ret = PTR_ERR(request);
		goto unlock;
	}

	payload = request->payload;
	ret = camss_ife860_lsc_encode_enable(ife, IFE860_CDM_ENABLE,
					     registers[IFE860_LSC_MODULE_CFG_INDEX],
					     &payload->enable);
	if (ret)
		rt_cdm_free_request(request);
	else
		ret = rt_cdm_transfer(supplier, cdm, ife, request, steps, ARRAY_SIZE(steps));
unlock:
	mutex_unlock(&cdm->transfer_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(camss_ife860_rt_cdm_upload_lsc);

int camss_ife860_rt_cdm_upload_caf(struct device *supplier, unsigned int ife,
				   u32 width, u32 height, struct ife860_caf_grid *grid)
{
	static const struct ife860_rt_cdm_step steps[] = {
		{ .stage = IFE860_CDM_LOAD,
		  .commands = offsetof(struct ife860_rt_cdm_caf_payload, fifo.commands),
		  .inline_irq = offsetof(struct ife860_rt_cdm_caf_payload, fifo.inline_irq),
		  .words = IFE860_CAF_CDM_WORDS },
		{ .stage = IFE860_CDM_ENABLE,
		  .commands = offsetof(struct ife860_rt_cdm_caf_payload, enable.commands),
		  .inline_irq = offsetof(struct ife860_rt_cdm_caf_payload, enable.inline_irq),
		  .words = IFE860_CAF_ENABLE_WORDS },
	};
	struct ife860_rt_cdm_request *request;
	struct ife860_rt_cdm_caf_payload *payload;
	struct ife860_caf_grid candidate;
	struct ife860_rt_cdm *cdm;
	dma_addr_t dmi_iova;
	int ret;

	cdm = rt_cdm_begin(supplier, ife);
	if (IS_ERR(cdm))
		return PTR_ERR(cdm);

	request = rt_cdm_alloc_request(supplier, sizeof(*payload));
	if (IS_ERR(request)) {
		ret = PTR_ERR(request);
		goto unlock;
	}

	payload = request->payload;
	dmi_iova = request->iova + offsetof(struct ife860_rt_cdm_caf_payload, dmi);
	ret = camss_ife860_caf_encode(ife, IFE860_CDM_LOAD, width, height, dmi_iova,
				      payload->dmi, &payload->fifo);
	if (ret)
		goto release;
	ret = camss_ife860_caf_encode_enable(ife, IFE860_CDM_ENABLE, true,
					     &payload->enable);
	if (ret)
		goto release;

	candidate = payload->fifo.grid;
	ret = rt_cdm_transfer(supplier, cdm, ife, request, steps, ARRAY_SIZE(steps));
	if (!ret)
		*grid = candidate;
	goto unlock;

release:
	rt_cdm_free_request(request);
unlock:
	mutex_unlock(&cdm->transfer_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(camss_ife860_rt_cdm_upload_caf);

static int ife860_rt_cdm_runtime_resume(struct device *dev)
{
	struct ife860_rt_cdm *cdm = dev_get_drvdata(dev);
	unsigned int i;
	int ret;

	ret = icc_bulk_enable(ARRAY_SIZE(cdm->paths), cdm->paths);
	if (ret)
		return ret;

	ret = clk_prepare_enable(cdm->ahb_clk);
	if (ret)
		goto disable_paths;

	for (i = 0; i < ARRAY_SIZE(cdm->engines); i++) {
		if (readl(cdm->engines[i].base) != RT_CDM_VERSION_2_1) {
			dev_err(dev, "IFE%u command engine has an unexpected version\n", i);
			ret = -ENODEV;
			goto disable_clock;
		}
	}
	return 0;

disable_clock:
	clk_disable_unprepare(cdm->ahb_clk);
disable_paths:
	icc_bulk_disable(ARRAY_SIZE(cdm->paths), cdm->paths);
	return ret;
}

static int ife860_rt_cdm_runtime_suspend(struct device *dev)
{
	struct ife860_rt_cdm *cdm = dev_get_drvdata(dev);

	if (READ_ONCE(cdm->inflight))
		return -EBUSY;

	clk_disable_unprepare(cdm->ahb_clk);
	icc_bulk_disable(ARRAY_SIZE(cdm->paths), cdm->paths);
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(ife860_rt_cdm_pm, ife860_rt_cdm_runtime_suspend,
				 ife860_rt_cdm_runtime_resume, NULL);

static int ife860_rt_cdm_probe(struct platform_device *pdev)
{
	static const char * const names[RT_CDM_ENGINES] = { "ife0", "ife1", "ife2" };
	struct device *dev = &pdev->dev;
	struct ife860_rt_cdm *cdm;
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,uke"))
		return -ENODEV;
	if (!rt_cdm_dma_domain(dev) || !dev_dma_coherent(dev))
		return dev_err_probe(dev, -ENODEV, "command DMA domain unavailable\n");

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return dev_err_probe(dev, ret, "unable to set 32-bit DMA mask\n");

	cdm = devm_kzalloc(dev, sizeof(*cdm), GFP_KERNEL);
	if (!cdm)
		return -ENOMEM;

	cdm->ahb_clk = devm_clk_get(dev, NULL);
	if (IS_ERR(cdm->ahb_clk))
		return dev_err_probe(dev, PTR_ERR(cdm->ahb_clk), "missing CPAS clock\n");

	cdm->paths[0].name = "ahb";
	cdm->paths[0].peak_bw = RT_CDM_AHB_PEAK_KBPS;
	cdm->paths[1].name = "sf_mnoc";
	cdm->paths[1].avg_bw = Bps_to_icc(RT_CDM_MNOC_MIN_BPS);
	cdm->paths[1].peak_bw = Bps_to_icc(RT_CDM_MNOC_MIN_BPS);
	ret = devm_of_icc_bulk_get(dev, ARRAY_SIZE(cdm->paths), cdm->paths);
	if (ret)
		return dev_err_probe(dev, ret, "command interconnect unavailable\n");
	if (!cdm->paths[0].path || !cdm->paths[1].path)
		return dev_err_probe(dev, -ENODEV, "command interconnect missing\n");

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		struct ife860_cdm_fifo *engine = &cdm->engines[i];
		struct resource *res;

		res = platform_get_resource_byname(pdev, IORESOURCE_MEM, names[i]);
		if (!res || res->start != RT_CDM_IFE0_BASE + i * RT_CDM_IFE_STRIDE ||
		    resource_size(res) != RT_CDM_REG_SIZE)
			return dev_err_probe(dev, -EINVAL, "%s register mismatch\n", names[i]);

		engine->base = devm_ioremap_resource(dev, res);
		if (IS_ERR(engine->base))
			return PTR_ERR(engine->base);

		engine->irq = platform_get_irq_byname(pdev, names[i]);
		if (engine->irq < 0)
			return engine->irq;

		ret = camss_ife860_cdm_fifo_init(dev, engine, names[i]);
		if (ret)
			return dev_err_probe(dev, ret, "cannot register %s command IRQ\n",
					     names[i]);
	}

	for (i = 0; i < ARRAY_SIZE(cdm->paths); i++) {
		ret = icc_disable(cdm->paths[i].path);
		if (ret)
			return dev_err_probe(dev, ret, "cannot initialize inactive interconnect\n");
	}
	ret = icc_bulk_set_bw(ARRAY_SIZE(cdm->paths), cdm->paths);
	if (ret)
		return dev_err_probe(dev, ret, "cannot configure command bandwidth\n");

	mutex_init(&cdm->transfer_lock);
	pm_runtime_enable(dev);
	/* Publish only after the consumer can safely request runtime power. */
	smp_store_release(&dev->driver_data, cdm);
	return 0;
}

static void ife860_rt_cdm_remove(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct ife860_rt_cdm *cdm = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&cdm->transfer_lock);
	ret = rt_cdm_reclaim(dev, cdm);
	mutex_unlock(&cdm->transfer_lock);
	if (ret) {
		dev_crit(dev, "Retaining command DMA after failed removal drain: %d\n", ret);
		return;
	}

	pm_runtime_disable(dev);
	if (!pm_runtime_status_suspended(dev)) {
		ife860_rt_cdm_runtime_suspend(dev);
		pm_runtime_set_suspended(dev);
	}
}

static const struct of_device_id ife860_rt_cdm_dt_match[] = {
	{ .compatible = "qcom,sm7675-camss-rt-cdm" },
	{ }
};
MODULE_DEVICE_TABLE(of, ife860_rt_cdm_dt_match);

static struct platform_driver ife860_rt_cdm_driver = {
	.probe = ife860_rt_cdm_probe,
	.remove = ife860_rt_cdm_remove,
	.driver = {
		.name = "qcom-camss-rt-cdm",
		.of_match_table = ife860_rt_cdm_dt_match,
		.pm = pm_ptr(&ife860_rt_cdm_pm),
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(ife860_rt_cdm_driver);

MODULE_DESCRIPTION("Qualcomm SM7675 CAMSS RT command dispatcher");
MODULE_LICENSE("GPL");
