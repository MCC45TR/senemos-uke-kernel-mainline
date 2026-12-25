// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/clk.h>
#include <linux/interconnect.h>
#include <linux/iommu.h>
#include <linux/module.h>
#include <linux/pm_domain.h>
#include <linux/pm_opp.h>
#include <linux/of.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/soc/qcom/ubwc.h>

#include "iris_core.h"
#include "iris_ctrls.h"
#include "iris_firmware.h"
#include "iris_vidc.h"
#include "iris_vpu_common.h"

static int iris_init_icc(struct iris_core *core)
{
	const struct icc_info *icc_tbl;
	u32 i = 0;

	icc_tbl = core->iris_platform_data->icc_tbl;

	core->icc_count = core->iris_platform_data->icc_tbl_size;
	core->icc_tbl = devm_kzalloc(core->dev,
				     sizeof(struct icc_bulk_data) * core->icc_count,
				     GFP_KERNEL);
	if (!core->icc_tbl)
		return -ENOMEM;

	for (i = 0; i < core->icc_count; i++) {
		core->icc_tbl[i].name = icc_tbl[i].name;
		core->icc_tbl[i].avg_bw = icc_tbl[i].bw_min_kbps;
		core->icc_tbl[i].peak_bw = 0;
	}

	return devm_of_icc_bulk_get(core->dev, core->icc_count, core->icc_tbl);
}

static int iris_init_power_domains(struct iris_core *core)
{
	int ret;

	struct dev_pm_domain_attach_data iris_pd_data = {
		.pd_names = core->iris_platform_data->pmdomain_tbl,
		.num_pd_names = core->iris_platform_data->pmdomain_tbl_size,
		.pd_flags = PD_FLAG_NO_DEV_LINK,
	};

	struct dev_pm_domain_attach_data iris_opp_pd_data = {
		.pd_names = core->iris_platform_data->opp_pd_tbl,
		.num_pd_names = core->iris_platform_data->opp_pd_tbl_size,
		.pd_flags = PD_FLAG_DEV_LINK_ON | PD_FLAG_REQUIRED_OPP,
	};

	struct dev_pm_opp_config iris_opp_clk_data = {
		.clk_names = core->iris_platform_data->opp_clk_tbl,
		.config_clks = dev_pm_opp_config_clks_simple,
	};

	ret = devm_pm_domain_attach_list(core->dev, &iris_pd_data, &core->pmdomain_tbl);
	if (ret < 0)
		return ret;

	ret = 0;
	if (iris_opp_pd_data.num_pd_names)
		ret = devm_pm_domain_attach_list(core->dev, &iris_opp_pd_data,
						&core->opp_pmdomain_tbl);
	/* backwards compatibility for incomplete ABI SM8250 */
	if (ret == -ENODEV &&
	    of_device_is_compatible(core->dev->of_node, "qcom,sm8250-venus")) {
		iris_opp_pd_data.num_pd_names--;
		ret = devm_pm_domain_attach_list(core->dev, &iris_opp_pd_data,
						 &core->opp_pmdomain_tbl);
	}
	if (ret < 0)
		return ret;

	ret = devm_pm_opp_set_config(core->dev, &iris_opp_clk_data);
	if (ret)
		return ret;

	return devm_pm_opp_of_add_table(core->dev);
}

static int iris_init_clocks(struct iris_core *core)
{
	int ret;

	ret = devm_clk_bulk_get_all(core->dev, &core->clock_tbl);
	if (ret < 0)
		return ret;

	core->clk_count = ret;

	return 0;
}

static int iris_init_reset_table(struct iris_core *core,
				 struct reset_control_bulk_data **resets,
				 const char * const *rst_tbl, u32 rst_tbl_size,
				 bool released)
{
	u32 i = 0;

	*resets = devm_kzalloc(core->dev,
			       sizeof(struct reset_control_bulk_data) * rst_tbl_size,
			       GFP_KERNEL);
	if (!*resets)
		return -ENOMEM;

	for (i = 0; i < rst_tbl_size; i++)
		(*resets)[i].id = rst_tbl[i];

	if (released)
		return devm_reset_control_bulk_get_exclusive_released(core->dev, rst_tbl_size,
								      *resets);

	return devm_reset_control_bulk_get_exclusive(core->dev, rst_tbl_size, *resets);
}

static int iris_init_resets(struct iris_core *core)
{
	int ret;

	ret = iris_init_reset_table(core, &core->resets,
				    core->iris_platform_data->clk_rst_tbl,
				    core->iris_platform_data->clk_rst_tbl_size, false);
	if (ret)
		return ret;

	if (!core->iris_platform_data->controller_rst_tbl_size)
		return 0;

	return iris_init_reset_table(core, &core->controller_resets,
				     core->iris_platform_data->controller_rst_tbl,
				     core->iris_platform_data->controller_rst_tbl_size,
				     core->iris_platform_data->vpu_ops->power_off ==
				     iris_sm7675_power_off);
}

static int iris_init_resources(struct iris_core *core)
{
	int ret;

	ret = iris_init_icc(core);
	if (ret)
		return ret;

	ret = iris_init_power_domains(core);
	if (ret)
		return ret;

	ret = iris_init_clocks(core);
	if (ret)
		return ret;

	return iris_init_resets(core);
}

static void iris_unreserve_iova_region(struct device *dev, struct dma_iova_state *iova_state)
{
	unsigned int i;

	if (!iova_state)
		return;

	for (i = 0; dma_iova_size(&iova_state[i]); i++)
		dma_iova_free(dev, &iova_state[i]);
}

static int iris_reserve_iova_region(struct device *dev, struct dma_iova_state **iova_state,
				    unsigned long start, unsigned long size)
{
	unsigned long dma_limit = dev->bus_dma_limit;
	struct iommu_domain *domain;
	unsigned long end, rem, chunk;
	struct dma_iova_state *state;
	unsigned int count = 0;
	int ret = -ENOMEM;

	end = start + size;
	domain = iommu_get_domain_for_dev(dev);
	/* DMA-IOMMU rounds the aperture start down to its smallest page. */
	if (domain && iommu_is_dma_domain(domain) && domain->geometry.force_aperture &&
	    domain->pgsize_bitmap &&
	    round_down(domain->geometry.aperture_start, BIT(__ffs(domain->pgsize_bitmap))) >= end) {
		*iova_state = NULL;
		return 0;
	}

	state = devm_kcalloc(dev, BITS_PER_TYPE(dma_addr_t) + 1, sizeof(*state), GFP_KERNEL);
	if (!state)
		return ret;

	rem = end - max(start, PAGE_SIZE);
	dev->bus_dma_limit = end - 1;

	while (rem) {
		chunk = min(end & -end, (u64)1 << (fls64(rem) - 1));

		if (!dma_iova_try_alloc(dev, &state[count], 0, chunk))
			goto err_free_iova;

		if (state[count].addr != end - chunk || state[count].__size != chunk)
			goto err_free_iova;

		rem -= chunk;
		end -= chunk;
		count++;
	}

	*iova_state = state;
	dev->bus_dma_limit = dma_limit;

	return 0;

err_free_iova:
	iris_unreserve_iova_region(dev, state);
	dev->bus_dma_limit = dma_limit;

	return ret;
}

static int iris_register_video_device(struct iris_core *core, enum domain_type type)
{
	struct video_device *vdev;
	int ret;

	vdev = video_device_alloc();
	if (!vdev)
		return -ENOMEM;

	vdev->release = video_device_release;
	vdev->fops = core->iris_v4l2_file_ops;
	vdev->vfl_dir = VFL_DIR_M2M;
	vdev->v4l2_dev = &core->v4l2_dev;
	vdev->device_caps = V4L2_CAP_VIDEO_M2M_MPLANE | V4L2_CAP_STREAMING;

	if (type == DECODER) {
		strscpy(vdev->name, "qcom-iris-decoder", sizeof(vdev->name));
		vdev->ioctl_ops = core->iris_v4l2_ioctl_ops_dec;
		core->vdev_dec = vdev;
	} else if (type == ENCODER) {
		strscpy(vdev->name, "qcom-iris-encoder", sizeof(vdev->name));
		vdev->ioctl_ops = core->iris_v4l2_ioctl_ops_enc;
		if (core->iris_platform_data == &sm7675_data)
			set_bit(V4L2_FL_VIDC_HLG, &vdev->flags);
		core->vdev_enc = vdev;
	} else {
		ret = -EINVAL;
		goto err_vdev_release;
	}

	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		goto err_vdev_release;

	video_set_drvdata(vdev, core);

	return 0;

err_vdev_release:
	video_device_release(vdev);

	return ret;
}

static void iris_remove(struct platform_device *pdev)
{
	struct iris_core *core;

	core = platform_get_drvdata(pdev);
	if (!core)
		return;
	mutex_lock(&core->lock);
	core->removing = true;
	iris_vpu_disable_irq(core);
	mutex_unlock(&core->lock);
	if (core->iris_platform_data->vpu_ops->power_off)
		synchronize_irq(core->irq);
	cancel_delayed_work_sync(&core->sys_error_handler);

	iris_core_deinit(core);

	video_unregister_device(core->vdev_dec);
	video_unregister_device(core->vdev_enc);

	v4l2_device_unregister(&core->v4l2_dev);

	iris_unreserve_iova_region(core->dev, core->iova_state);

	mutex_destroy(&core->lock);
}

static void iris_sys_error_handler(struct work_struct *work)
{
	struct iris_core *core =
			container_of(work, struct iris_core, sys_error_handler.work);

	iris_core_deinit(core);
	iris_core_init(core);
}

static int iris_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct iris_core *core;
	u64 dma_mask;
	int ret;

	core = devm_kzalloc(&pdev->dev, sizeof(*core), GFP_KERNEL);
	if (!core)
		return -ENOMEM;
	core->dev = dev;

	core->state = IRIS_CORE_DEINIT;
	mutex_init(&core->lock);
	init_completion(&core->core_init_done);

	core->response_packet = devm_kzalloc(core->dev, IFACEQ_CORE_PKT_SIZE, GFP_KERNEL);
	if (!core->response_packet)
		return -ENOMEM;

	INIT_LIST_HEAD(&core->instances);
	INIT_DELAYED_WORK(&core->sys_error_handler, iris_sys_error_handler);

	core->reg_base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(core->reg_base))
		return PTR_ERR(core->reg_base);

	core->irq = platform_get_irq(pdev, 0);
	if (core->irq < 0)
		return core->irq;

	core->iris_platform_data = of_device_get_match_data(core->dev);
	core->iris_firmware_desc = core->iris_platform_data->firmware_desc;
	core->iris_firmware_data = core->iris_firmware_desc->firmware_data;

	/* Avoid a powered startup/unwind when the private Uke firmware is absent. */
	if (core->iris_platform_data == &sm7675_data) {
		ret = iris_fw_check_available(core);
		if (ret)
			return dev_err_probe(dev, ret, "native video firmware unavailable\n");
	}

	core->ubwc_cfg = qcom_ubwc_config_get_data();
	if (IS_ERR(core->ubwc_cfg))
		return PTR_ERR(core->ubwc_cfg);

	if (core->iris_platform_data->vpu_ops->power_off)
		ret = devm_request_threaded_irq(core->dev, core->irq, NULL,
					iris_hfi_oneshot_handler,
					IRQF_ONESHOT | IRQF_TRIGGER_HIGH | IRQF_NO_AUTOEN,
					"iris", core);
	else
		ret = devm_request_threaded_irq(core->dev, core->irq, iris_hfi_isr,
					iris_hfi_isr_handler,
					IRQF_TRIGGER_HIGH | IRQF_NO_AUTOEN,
					"iris", core);
	if (ret)
		return ret;

	iris_init_ops(core);

	ret = iris_init_resources(core);
	if (ret)
		return ret;

	ret = iris_reserve_iova_region(dev, &core->iova_state, IRIS_NP_RESERVE_IOVA_START,
				       IRIS_NP_RESERVE_IOVA_SIZE);
	if (ret)
		return ret;

	iris_session_init_caps(core);

	ret = v4l2_device_register(dev, &core->v4l2_dev);
	if (ret)
		goto err_unresv_iova_region;

	ret = iris_register_video_device(core, DECODER);
	if (ret)
		goto err_v4l2_unreg;

	ret = iris_register_video_device(core, ENCODER);
	if (ret)
		goto err_vdev_unreg_dec;

	platform_set_drvdata(pdev, core);

	dma_mask = core->iris_platform_data->dma_mask;

	ret = dma_set_mask_and_coherent(dev, dma_mask);
	if (ret)
		goto err_vdev_unreg_enc;

	dma_set_max_seg_size(&pdev->dev, DMA_BIT_MASK(32));
	dma_set_seg_boundary(&pdev->dev, DMA_BIT_MASK(32));

	/*
	 * On Uke, completed short encoder sessions can release the video
	 * power domains sooner. The runtime reference still covers live jobs.
	 */
	pm_runtime_set_autosuspend_delay(core->dev,
					of_machine_is_compatible("xiaomi,uke") ?
					750 : AUTOSUSPEND_DELAY_VALUE);
	pm_runtime_use_autosuspend(core->dev);
	ret = devm_pm_runtime_enable(core->dev);
	if (ret)
		goto err_vdev_unreg_enc;

	return 0;

err_vdev_unreg_enc:
	video_unregister_device(core->vdev_enc);
err_vdev_unreg_dec:
	video_unregister_device(core->vdev_dec);
err_v4l2_unreg:
	v4l2_device_unregister(&core->v4l2_dev);
err_unresv_iova_region:
	iris_unreserve_iova_region(dev, core->iova_state);

	return ret;
}

static int __maybe_unused iris_pm_suspend(struct device *dev)
{
	struct iris_core *core;
	int ret = 0;

	core = dev_get_drvdata(dev);

	mutex_lock(&core->lock);
	if (core->state != IRIS_CORE_INIT)
		goto exit;

	ret = iris_hfi_pm_suspend(core);

exit:
	mutex_unlock(&core->lock);

	return ret;
}

static int __maybe_unused iris_pm_resume(struct device *dev)
{
	struct iris_core *core;
	int ret = 0;

	core = dev_get_drvdata(dev);

	mutex_lock(&core->lock);
	if (core->state != IRIS_CORE_INIT)
		goto exit;

	ret = iris_hfi_pm_resume(core);
	pm_runtime_mark_last_busy(core->dev);

exit:
	mutex_unlock(&core->lock);

	return ret;
}

static const struct dev_pm_ops iris_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend,
				pm_runtime_force_resume)
	SET_RUNTIME_PM_OPS(iris_pm_suspend, iris_pm_resume, NULL)
};

static const struct of_device_id iris_dt_match[] = {
	{
		.compatible = "qcom,sm7675-iris",
		.data = &sm7675_data,
	},
	{
		.compatible = "qcom,milos-iris",
		.data = &milos_data,
	},
	{
		.compatible = "qcom,qcs8300-iris",
		.data = &qcs8300_data,
	},
	{
		.compatible = "qcom,sc7280-venus",
		.data = &sc7280_data,
	},
	{
		.compatible = "qcom,sm8250-venus",
		.data = &sm8250_data,
	},
	{
		.compatible = "qcom,sm8550-iris",
		.data = &sm8550_data,
	},
	{
		.compatible = "qcom,sm8650-iris",
		.data = &sm8650_data,
	},
	{
		.compatible = "qcom,sm8750-iris",
		.data = &sm8750_data,
	},
	{
		.compatible = "qcom,x1p42100-iris",
		.data = &x1p42100_data,
	},
	{ },
};
MODULE_DEVICE_TABLE(of, iris_dt_match);

static ssize_t uke_hfi_replies_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const char * const names[UKE_HFI_COUNTERS] = {
		[UKE_HFI_CMD_OPEN] = "HFI_CMD_OPEN",
		[UKE_HFI_CMD_CLOSE] = "HFI_CMD_CLOSE",
		[UKE_HFI_CMD_START] = "HFI_CMD_START",
		[UKE_HFI_CMD_STOP] = "HFI_CMD_STOP",
		[UKE_HFI_CMD_DRAIN] = "HFI_CMD_DRAIN",
		[UKE_HFI_CMD_RESUME] = "HFI_CMD_RESUME",
		[UKE_HFI_CMD_BUFFER] = "HFI_CMD_BUFFER",
		[UKE_HFI_CMD_DELIVERY_MODE] = "HFI_CMD_DELIVERY_MODE",
		[UKE_HFI_CMD_SUBSCRIBE_MODE] = "HFI_CMD_SUBSCRIBE_MODE",
		[UKE_HFI_CMD_SETTINGS_CHANGE] = "HFI_CMD_SETTINGS_CHANGE",
		[UKE_HFI_CMD_PAUSE] = "HFI_CMD_PAUSE",
		[UKE_HFI_PROP_QUALITY_MODE] = "HFI_PROP_QUALITY_MODE",
		[UKE_HFI_PROP_STAGE] = "HFI_PROP_STAGE",
		[UKE_HFI_PROP_PIPE] = "HFI_PROP_PIPE",
		[UKE_HFI_PROP_FRAME_RATE] = "HFI_PROP_FRAME_RATE",
		[UKE_HFI_PROP_PROFILE] = "HFI_PROP_PROFILE",
		[UKE_HFI_PROP_LEVEL] = "HFI_PROP_LEVEL",
		[UKE_HFI_PROP_TIER] = "HFI_PROP_TIER",
		[UKE_HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT] = "HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT",
		[UKE_HFI_PROP_PICTURE_TYPE] = "HFI_PROP_PICTURE_TYPE",
		[UKE_HFI_PROP_NO_OUTPUT] = "HFI_PROP_NO_OUTPUT",
		[UKE_HFI_PROP_BITSTREAM_RESOLUTION] = "HFI_PROP_BITSTREAM_RESOLUTION",
		[UKE_HFI_PROP_CROP_OFFSETS] = "HFI_PROP_CROP_OFFSETS",
		[UKE_HFI_PROP_LUMA_CHROMA_BIT_DEPTH] = "HFI_PROP_LUMA_CHROMA_BIT_DEPTH",
		[UKE_HFI_PROP_CODED_FRAMES] = "HFI_PROP_CODED_FRAMES",
		[UKE_HFI_PROP_PIC_ORDER_CNT_TYPE] = "HFI_PROP_PIC_ORDER_CNT_TYPE",
		[UKE_HFI_PROP_SIGNAL_COLOR_INFO] = "HFI_PROP_SIGNAL_COLOR_INFO",
		[UKE_HFI_OTHER_PROPERTY] = "HFI_OTHER_PROPERTY",
		[UKE_HFI_OTHER_COMMAND] = "HFI_OTHER_COMMAND",
		[UKE_HFI_INFORMATION] = "HFI_INFORMATION",
		[UKE_HFI_SESSION_ERROR] = "HFI_SESSION_ERROR",
	};
	struct iris_core *core = dev_get_drvdata(dev);
	ssize_t n;
	int i;

	if (core->iris_platform_data != &sm7675_data)
		return -ENODEV;
	n = sysfs_emit(buf, "reply decoder encoder\n");
	for (i = 0; i < UKE_HFI_COUNTERS; i++)
		n += sysfs_emit_at(buf, n, "%s %lld %lld\n", names[i],
				   atomic64_read(&core->uke_hfi[0][i]),
				   atomic64_read(&core->uke_hfi[1][i]));
	return n;
}
static DEVICE_ATTR_ADMIN_RO(uke_hfi_replies);

static struct attribute *iris_uke_attrs[] = {
	&dev_attr_uke_hfi_replies.attr, NULL,
};
ATTRIBUTE_GROUPS(iris_uke);

static struct platform_driver qcom_iris_driver = {
	.probe = iris_probe,
	.remove = iris_remove,
	.driver = {
		.name = "qcom-iris",
		.dev_groups = iris_uke_groups,
		.of_match_table = iris_dt_match,
		.pm = &iris_pm_ops,
	},
};

module_platform_driver(qcom_iris_driver);
MODULE_DESCRIPTION("Qualcomm iris video driver");
MODULE_LICENSE("GPL");
