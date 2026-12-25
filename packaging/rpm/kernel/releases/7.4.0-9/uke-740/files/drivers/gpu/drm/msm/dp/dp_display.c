// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2017-2020, The Linux Foundation. All rights reserved.
 */

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/debugfs.h>
#include <linux/component.h>
#include <linux/of_irq.h>
#include <linux/phy/phy.h>
#include <linux/delay.h>
#include <linux/string_choices.h>
#include <linux/workqueue.h>
#include <drm/display/drm_dp_aux_bus.h>
#include <drm/display/drm_dp_mst_helper.h>
#include <drm/display/drm_hdmi_audio_helper.h>
#include <drm/drm_edid.h>
#include <drm/drm_panel.h>
#include <drm/uke-o82-fit.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_drv.h>

#include "msm_drv.h"
#include "msm_kms.h"
#include "dp_ctrl.h"
#include "dp_aux.h"
#include "dp_reg.h"
#include "dp_link.h"
#include "dp_panel.h"
#include "dp_display.h"
#include "dp_drm.h"
#include "dp_audio.h"
#include "dp_debug.h"
#include "dp_utils.h"
#include "dp_mst_drm.h"

static bool psr_enabled = false;
module_param(psr_enabled, bool, 0);
MODULE_PARM_DESC(psr_enabled, "enable PSR for eDP and DP displays");

#define HPD_STRING_SIZE 30
#define SST_RECOVERY_ATTEMPTS 6
#define SST_RECOVERY_DELAY_MS 500

enum {
	ISR_DISCONNECTED,
	ISR_CONNECT_PENDING,
	ISR_CONNECTED,
	ISR_HPD_IO_GLITCH_COUNT,
	ISR_IRQ_HPD_PULSE_COUNT,
	ISR_HPD_REPLUG_COUNT,
};

struct msm_dp_display_private {
	int irq;

	unsigned int id;

	/* state variables */
	bool core_initialized;
	bool audio_supported;
	bool color_needs_flush;
	bool stream_pm_active;
	bool hpd_pm_active; /* Serialized by the bridge hpd_state_mutex. */
	bool stream_link_attempted;
	bool sink_mst_capable;
	struct work_struct link_status_work;
	bool link_failed;
	bool link_status_notified;
	bool sst_link_unavailable;
	u8 sst_recovery_attempts;
	u32 sst_recovery_attachment;
	struct delayed_work sst_recovery_work;
	bool dsc_policy_changed;
	bool dsc_control_bound;
	struct delayed_work dsc_health_work;

	struct mutex plugged_lock;
	struct mutex cec_lock;
	bool cec_registered;
	bool plugged;
	u32 attachment;
	const struct drm_edid *cached_edid;

	struct drm_device *drm_dev;

	struct drm_dp_aux *aux;
	struct msm_dp_link    *link;
	struct msm_dp_panel   *panel;
	struct msm_dp_ctrl    *ctrl;

	struct msm_dp msm_dp_display;

	/* wait for audio signaling */
	struct completion audio_comp;

	/* HPD IRQ handling */
	spinlock_t irq_thread_lock;
	u32 hpd_isr_status;
	bool ctrl_irq_quiesced;

	bool wide_bus_supported;

	struct msm_dp_audio *audio;

	void __iomem *ahb_base;
	size_t ahb_len;

	void __iomem *aux_base;
	size_t aux_len;

	void __iomem *link_base;
	size_t link_len;

	void __iomem *mst2link_base;
	size_t mst2link_len;

	void __iomem *mst3link_base;
	size_t mst3link_len;

	void __iomem *pixel_base[DP_STREAM_MAX];
	size_t pixel_len[DP_STREAM_MAX];
};

struct msm_dp_desc {
	phys_addr_t io_start;
	unsigned int id;
	bool wide_bus_supported;
};

static const struct msm_dp_desc msm_dp_desc_glymur[] = {
	{ .io_start = 0x0af54000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0af5c000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x0af64000, .id = MSM_DP_CONTROLLER_2, .wide_bus_supported = true },
	{ .io_start = 0x0af6c000, .id = MSM_DP_CONTROLLER_3, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sa8775p[] = {
	{ .io_start = 0x0af54000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0af5c000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x22154000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x2215c000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sdm845[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0 },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sc7180[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sc7280[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0aea0000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sc8180x[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0ae98000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x0ae9a000, .id = MSM_DP_CONTROLLER_2, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sc8280xp[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0ae98000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x0ae9a000, .id = MSM_DP_CONTROLLER_2, .wide_bus_supported = true },
	{ .io_start = 0x0aea0000, .id = MSM_DP_CONTROLLER_3, .wide_bus_supported = true },
	{ .io_start = 0x22090000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x22098000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x2209a000, .id = MSM_DP_CONTROLLER_2, .wide_bus_supported = true },
	{ .io_start = 0x220a0000, .id = MSM_DP_CONTROLLER_3, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_sm8650[] = {
	{ .io_start = 0x0af54000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{}
};

static const struct msm_dp_desc msm_dp_desc_x1e80100[] = {
	{ .io_start = 0x0ae90000, .id = MSM_DP_CONTROLLER_0, .wide_bus_supported = true },
	{ .io_start = 0x0ae98000, .id = MSM_DP_CONTROLLER_1, .wide_bus_supported = true },
	{ .io_start = 0x0ae9a000, .id = MSM_DP_CONTROLLER_2, .wide_bus_supported = true },
	{ .io_start = 0x0aea0000, .id = MSM_DP_CONTROLLER_3, .wide_bus_supported = true },
	{}
};

static const struct of_device_id msm_dp_dt_match[] = {
	{ .compatible = "qcom,glymur-dp", .data = &msm_dp_desc_glymur },
	{ .compatible = "qcom,sa8775p-dp", .data = &msm_dp_desc_sa8775p },
	{ .compatible = "qcom,sc7180-dp", .data = &msm_dp_desc_sc7180 },
	{ .compatible = "qcom,sc7280-dp", .data = &msm_dp_desc_sc7280 },
	{ .compatible = "qcom,sc7280-edp", .data = &msm_dp_desc_sc7280 },
	{ .compatible = "qcom,sc8180x-dp", .data = &msm_dp_desc_sc8180x },
	{ .compatible = "qcom,sc8180x-edp", .data = &msm_dp_desc_sc8180x },
	{ .compatible = "qcom,sc8280xp-dp", .data = &msm_dp_desc_sc8280xp },
	{ .compatible = "qcom,sc8280xp-edp", .data = &msm_dp_desc_sc8280xp },
	{ .compatible = "qcom,sdm845-dp", .data = &msm_dp_desc_sdm845 },
	{ .compatible = "qcom,sm8350-dp", .data = &msm_dp_desc_sc7180 },
	{ .compatible = "qcom,sm7675-dp", .data = &msm_dp_desc_sm8650 },
	{ .compatible = "qcom,sm8650-dp", .data = &msm_dp_desc_sm8650 },
	{ .compatible = "qcom,x1e80100-dp", .data = &msm_dp_desc_x1e80100 },
	{}
};
MODULE_DEVICE_TABLE(of, msm_dp_dt_match);

static struct msm_dp_display_private *dev_get_dp_display_private(struct device *dev)
{
	struct msm_dp *dp = dev_get_drvdata(dev);

	return container_of(dp, struct msm_dp_display_private, msm_dp_display);
}

void msm_dp_display_signal_audio_start(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	reinit_completion(&dp->audio_comp);
}

void msm_dp_display_signal_audio_complete(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	complete_all(&dp->audio_comp);
}

static int msm_dp_display_bind(struct device *dev, struct device *master,
			   void *data)
{
	int rc = 0;
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	struct msm_drm_private *priv = dev_get_drvdata(master);
	struct drm_device *drm = priv->dev;

	dp->msm_dp_display.drm_dev = drm;
	priv->kms->dp[dp->id] = &dp->msm_dp_display;

	dp->drm_dev = drm;
	dp->aux->drm_dev = drm;
	rc = msm_dp_aux_register(dp->aux);
	if (rc) {
		DRM_ERROR("DRM DP AUX register failed\n");
		goto end;
	}

	scoped_guard(mutex, &dp->plugged_lock)
		dp->dsc_control_bound = true;
	dp->msm_dp_display.mst_lid_policy =
		of_machine_is_compatible("xiaomi,uke") &&
		of_device_is_compatible(dev->of_node, "qcom,sm7675-dp");
	return 0;
end:
	return rc;
}

static bool msm_dp_display_uses_idle_aux(struct msm_dp_display_private *dp);
static void msm_dp_display_host_phy_exit(struct msm_dp_display_private *dp);
static void msm_dp_display_set_detached(struct msm_dp_display_private *dp, bool detached);

static void msm_dp_display_unbind(struct device *dev, struct device *master,
			      void *data)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	struct msm_drm_private *priv = dev_get_drvdata(master);
	bool drop_attachment = false;

	scoped_guard(mutex, &dp->plugged_lock) {
		dp->dsc_control_bound = false;
		/* A component can go away without a preceding HPD low.
		 * The attachment owns one reference, separate from any
		 * stream still waiting for its post-disable callback.
		 */
		if (dp->plugged && msm_dp_display_uses_idle_aux(dp)) {
			drop_attachment = true;
			msm_dp_aux_enable_xfers(dp->aux, false);
			if (!READ_ONCE(dp->stream_pm_active)) {
				msm_dp_display_set_detached(dp, true);
				msm_dp_display_host_phy_exit(dp);
			}
		}
		dp->dsc_policy_changed = false;
		dp->link_failed = false;
		dp->plugged = false;
		dp->sst_recovery_attempts = 0;
		WRITE_ONCE(dp->attachment, dp->attachment + 1);
		WRITE_ONCE(dp->sst_link_unavailable, false);
		drm_edid_free(dp->cached_edid);
		dp->cached_edid = NULL;
	}
	cancel_delayed_work_sync(&dp->sst_recovery_work);
	cancel_delayed_work_sync(&dp->dsc_health_work);
	cancel_work_sync(&dp->link_status_work);
	scoped_guard(mutex, &dp->cec_lock) {
		if (dp->cec_registered)
			drm_dp_cec_unregister_connector(dp->aux);
		dp->cec_registered = false;
	}
	of_dp_aux_depopulate_bus(dp->aux);

	msm_dp_aux_unregister(dp->aux);
	if (drop_attachment)
		pm_runtime_put_sync(dev);
	scoped_guard(mutex, &dp->plugged_lock)
		dp->drm_dev = NULL;
	dp->aux->drm_dev = NULL;
	priv->kms->dp[dp->id] = NULL;
}

static const struct component_ops msm_dp_display_comp_ops = {
	.bind = msm_dp_display_bind,
	.unbind = msm_dp_display_unbind,
};

static int msm_dp_display_lttpr_init(struct msm_dp_display_private *dp, u8 *dpcd)
{
	u8 caps[DP_LTTPR_COMMON_CAP_SIZE];
	int rc, lttpr_count;

	/* An AUX failure can leave a partial read from a different route. */
	memset(dp->link->lttpr_common_caps, 0, sizeof(dp->link->lttpr_common_caps));
	if (drm_dp_read_lttpr_common_caps(dp->aux, dpcd, caps))
		return 0;
	memcpy(dp->link->lttpr_common_caps, caps, sizeof(caps));

	lttpr_count = drm_dp_lttpr_count(dp->link->lttpr_common_caps);
	rc = drm_dp_lttpr_init(dp->aux, lttpr_count);
	if (rc) {
		DRM_ERROR("failed to set LTTPRs transparency mode, rc=%d\n", rc);
		return 0;
	}

	return lttpr_count;
}

static int msm_dp_display_mst_enable(struct msm_dp_display_private *dp)
{
	struct msm_dp *msm_dp = &dp->msm_dp_display;
	int ret;

	/* Clear any pre-existing MST state before enabling MST. */
	ret = drm_dp_dpcd_write_byte(dp->aux, DP_MSTM_CTRL, 0);
	if (ret < 0) {
		DRM_ERROR("failed to clear DP_MSTM_CTRL, ret=%d\n", ret);
		return ret;
	}

	/* Learn capability at discovery. The atomic transaction owns FEC use. */
	msm_dp->mst_fec_cap = 0;
	if (of_device_is_compatible(msm_dp->pdev->dev.of_node, "qcom,sm7675-dp") &&
	    dp->wide_bus_supported &&
	    (msm_dp->mst_lid_policy ? READ_ONCE(dp->panel->dsc_requested) :
				     READ_ONCE(dp->panel->dsc_force)) &&
	    (dp->panel->fec_cap & DP_FEC_CAPABLE))
		msm_dp->mst_fec_cap = dp->panel->fec_cap;
	msm_dp->mst_active = true;
	ret = msm_dp_mst_display_set_mgr_state(msm_dp, true);
	if (ret < 0) {
		msm_dp->mst_active = false;
		drm_dp_dpcd_write_byte(dp->aux, DP_MSTM_CTRL, 0);
		return ret;
	}

	/* The bridge HPD handler updates the root connector after this returns. */
	return 0;
}

static int msm_dp_display_process_hpd_high(struct msm_dp_display_private *dp)
{
	struct drm_connector *connector = dp->msm_dp_display.connector;
	enum drm_dp_mst_mode mst_mode = DRM_DP_SST;
	int rc = 0;
	u8 dpcd[DP_RECEIVER_CAP_SIZE];
	const struct drm_edid *drm_edid = NULL;

	lockdep_assert_held(&dp->plugged_lock);

	rc = drm_dp_read_dpcd_caps(dp->aux, dpcd);
	if (rc)
		goto end;

	dp->link->lttpr_count = msm_dp_display_lttpr_init(dp, dpcd);

	rc = msm_dp_panel_read_link_caps(dp->panel, connector);
	if (rc)
		goto end;
	if (of_device_is_compatible(dp->msm_dp_display.pdev->dev.of_node, "qcom,sm7675-dp")) {
		int lanes = msm_dp_ctrl_get_lane_count(dp->ctrl);

		if (!is_lane_count_valid(lanes)) {
			rc = -ENOTCONN;
			goto end;
		}
		dp->link->link_caps.num_lanes = min_t(u32, dp->link->link_caps.num_lanes, lanes);
	}

	if (msm_dp_ctrl_get_stream_cnt(dp->ctrl) > 1)
		mst_mode = drm_dp_read_mst_cap(dp->aux, dp->panel->dpcd);
	dp->sink_mst_capable = mst_mode == DRM_DP_MST;

	if (mst_mode != DRM_DP_MST) {
		drm_edid = drm_edid_read_ddc(connector, &dp->aux->ddc);

		if (!drm_edid) {
			DRM_ERROR("panel edid read failed\n");
			/* check edid read fail is due to unplug */
			if (!msm_dp_aux_is_link_connected(dp->aux))
				return -ENOTCONN;
		}
	}

	msm_dp_link_process_request(dp->link, false);

	if (!dp->msm_dp_display.is_edp)
		drm_dp_set_subconnector_property(connector,
						 connector_status_connected,
						 dp->panel->dpcd,
						 dp->panel->downstream_ports);

	dp->msm_dp_display.psr_supported = dp->panel->psr_cap.version && psr_enabled;

	msm_dp_panel_handle_sink_request(dp->panel, drm_edid);

	/*
	 * set sink to normal operation mode -- D0
	 * before dpcd read
	 */
	msm_dp_link_psm_config(dp->link, &dp->link->link_caps, false);

	if (mst_mode == DRM_DP_MST)
		rc = msm_dp_display_mst_enable(dp);

	msm_dp_link_reset_phy_params_vx_px(dp->link);

	if (!rc) {
		if (dp->msm_dp_display.is_edp) {
			drm_edid_connector_update(connector, drm_edid);
			WRITE_ONCE(dp->audio_supported, connector->display_info.has_audio);
		} else {
			/* Publish the external EDID only from the DRM mode probe. */
			drm_edid_free(dp->cached_edid);
			dp->cached_edid = drm_edid;
			drm_edid = NULL;
		}
	}

end:
	drm_edid_free(drm_edid);
	return rc;
}

/**
 * msm_dp_display_host_phy_init() - start up DP PHY
 * @dp: main display data structure
 *
 * Prepare DP PHY for the AUX transactions to succeed.
 *
 * Return: 1 for a new PHY reference, 0 for an existing one, or a negative
 * error if the provider refused initialization.
 */
static int msm_dp_display_host_phy_init(struct msm_dp_display_private *dp)
{
	return msm_dp_ctrl_phy_init(dp->ctrl);
}

static void msm_dp_display_host_phy_exit(struct msm_dp_display_private *dp)
{
	int ret = msm_dp_ctrl_phy_exit(dp->ctrl);

	if (ret)
		drm_err(dp->drm_dev, "DP PHY release failed: %d\n", ret);
}

static bool msm_dp_display_uses_idle_aux(struct msm_dp_display_private *dp)
{
	return !dp->msm_dp_display.is_edp &&
	       of_device_is_compatible(dp->msm_dp_display.pdev->dev.of_node,
				       "qcom,sm7675-dp");
}

/*
 * The AHB interrupt ACK also writes the source enables. Serialize it
 * with masking the last detached link, even if an AUX client still
 * holds runtime PM. Leave the independent HPD interrupt path alive.
 */
static void msm_dp_display_set_detached(struct msm_dp_display_private *dp,
					bool detached)
{
	unsigned long flags;

	lockdep_assert_held(&dp->plugged_lock);
	if (!msm_dp_display_uses_idle_aux(dp))
		return;

	spin_lock_irqsave(&dp->irq_thread_lock, flags);
	if (dp->ctrl_irq_quiesced != detached) {
		dp->ctrl_irq_quiesced = detached;
		if (detached)
			msm_dp_ctrl_disable_irq(dp->ctrl);
		else
			msm_dp_ctrl_enable_irq(dp->ctrl);
	}
	spin_unlock_irqrestore(&dp->irq_thread_lock, flags);
}

static int msm_dp_display_restore_idle_aux(struct msm_dp_display_private *dp)
{
	int ret;

	lockdep_assert_held(&dp->plugged_lock);

	/* Restore AUX-only operation after main-link power-off. */
	ret = msm_dp_ctrl_reinit_phy(dp->ctrl, true);
	if (ret)
		return ret;

	msm_dp_ctrl_enable_irq(dp->ctrl);
	msm_dp_aux_init(dp->aux);
	msm_dp_aux_enable_xfers(dp->aux, true);
	return 0;
}

static int msm_dp_display_host_init(struct msm_dp_display_private *dp)
{
	int ret;

	drm_dbg_dp(dp->drm_dev, "type=%d core_init=%d\n",
		dp->msm_dp_display.connector_type, dp->core_initialized);

	ret = msm_dp_ctrl_core_clk_enable(dp->ctrl);
	if (ret)
		return ret;

	msm_dp_ctrl_reset(dp->ctrl, dp->panel);
	if (!dp->ctrl_irq_quiesced)
		msm_dp_ctrl_enable_irq(dp->ctrl);
	msm_dp_aux_init(dp->aux);
	dp->core_initialized = true;

	return 0;
}

static void msm_dp_display_host_deinit(struct msm_dp_display_private *dp)
{
	drm_dbg_dp(dp->drm_dev, "type=%d core_init=%d\n",
		dp->msm_dp_display.connector_type, dp->core_initialized);

	msm_dp_ctrl_reset(dp->ctrl, dp->panel);
	msm_dp_ctrl_disable_irq(dp->ctrl);
	msm_dp_aux_deinit(dp->aux);
	msm_dp_ctrl_core_clk_disable(dp->ctrl);
	dp->core_initialized = false;
}

static void msm_dp_display_handle_video_request(struct msm_dp_display_private *dp)
{
	if (dp->link->sink_request & DP_TEST_LINK_VIDEO_PATTERN) {
		if (READ_ONCE(dp->panel->hdr_active))
			dp->link->test_response = DP_TEST_NAK;
		else
			dp->panel->video_test = true;
		msm_dp_link_send_test_response(dp->link);
	}
}

static int msm_dp_display_handle_irq_hpd(struct msm_dp_display_private *dp)
{
	u32 sink_request = dp->link->sink_request;
	int ret;

	drm_dbg_dp(dp->drm_dev, "%d\n", sink_request);

	ret = msm_dp_ctrl_handle_sink_request(dp->ctrl, dp->panel);
	if (ret) {
		WRITE_ONCE(dp->panel->dsc_last_error, ret);
		msm_dp_display_set_link_failure(&dp->msm_dp_display, true);
		return ret;
	}

	if (sink_request & DP_TEST_LINK_VIDEO_PATTERN)
		msm_dp_display_handle_video_request(dp);

	return 0;
}

static int msm_dp_display_check_sst_attachment(struct msm_dp_display_private *dp)
{
	struct msm_dp_link_info *caps = &dp->link->link_caps;
	u32 rate, lanes;
	int ret;

	lockdep_assert_held(&dp->plugged_lock);

	if (!msm_dp_display_uses_idle_aux(dp) || dp->msm_dp_display.mst_active ||
	    READ_ONCE(dp->stream_pm_active) || READ_ONCE(dp->msm_dp_display.active_stream_cnt) ||
	    (dp->link->sink_request & (DP_TEST_LINK_TRAINING | DP_TEST_LINK_PHY_TEST_PATTERN)))
		return 0;

	ret = msm_dp_ctrl_validate_sst_link(dp->ctrl, dp->panel);
	if (ret)
		return ret;
	rate = dp->link->link_params.rate;
	lanes = dp->link->link_params.num_lanes;
	if (!rate || !is_lane_count_valid(lanes))
		return -EPROTO;
	ret = msm_dp_display_restore_idle_aux(dp);
	if (ret)
		return ret;

	/* Constrain the first atomic check to the measured transport budget. */
	caps->rate = min(caps->rate, rate);
	caps->num_lanes = min(caps->num_lanes, lanes);
	return 0;
}

static int msm_dp_hpd_plug_locked(struct msm_dp_display_private *dp)
{
	bool phy_started;
	int ret;
	struct platform_device *pdev = dp->msm_dp_display.pdev;

	lockdep_assert_held(&dp->plugged_lock);
	if (msm_dp_display_uses_idle_aux(dp) && !dp->dsc_control_bound)
		return -ENODEV;

	drm_dbg_dp(dp->drm_dev, "Before, type=%d sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	if (dp->plugged)
		return 0;

	ret = pm_runtime_resume_and_get(&pdev->dev);
	if (ret) {
		DRM_ERROR("failed to pm_runtime_resume\n");
		return ret;
	}

	ret = msm_dp_display_host_phy_init(dp);
	if (ret < 0) {
		pm_runtime_put_sync(&pdev->dev);
		return ret;
	}
	phy_started = ret > 0;
	msm_dp_display_set_detached(dp, false);
	msm_dp_aux_enable_xfers(dp->aux, true);

	ret = msm_dp_display_process_hpd_high(dp);
	if (!ret) {
		ret = msm_dp_display_check_sst_attachment(dp);
		if (ret) {
			WRITE_ONCE(dp->sst_link_unavailable, true);
			WRITE_ONCE(dp->panel->dsc_last_error, ret);
			drm_edid_free(dp->cached_edid);
			dp->cached_edid = NULL;
		}
	}
	if (ret) {
		dp->sink_mst_capable = false;
		if (phy_started) {
			msm_dp_aux_enable_xfers(dp->aux, false);
			if (!READ_ONCE(dp->stream_pm_active))
				msm_dp_display_set_detached(dp, true);
			msm_dp_display_host_phy_exit(dp);
		}
		pm_runtime_put_sync(&pdev->dev);
		return ret;
	}

	drm_dbg_dp(dp->drm_dev, "After, type=%d sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	dp->link_failed = false;
	dp->link_status_notified = false;
	dp->panel->dsc_failed = false;
	dp->panel->dsc_last_error = 0;
	WRITE_ONCE(dp->sst_link_unavailable, false);
	dp->sst_recovery_attempts = 0;
	dp->plugged = true;

	return 0;
}

static void msm_dp_display_queue_sst_recovery(struct msm_dp_display_private *dp);

static bool msm_dp_display_sst_transport_failure(int error)
{
	return error == -ECONNRESET || error == -ETIMEDOUT ||
	       error == -ENOTCONN || error == -ENOLINK || error == -EIO;
}

static int msm_dp_hpd_plug_retry_locked(struct msm_dp_display_private *dp)
{
	int ret;

	lockdep_assert_held(&dp->plugged_lock);
	ret = msm_dp_hpd_plug_locked(dp);
	if (msm_dp_display_sst_transport_failure(ret) &&
	    dp->sst_link_unavailable && msm_dp_display_uses_idle_aux(dp) &&
	    !dp->msm_dp_display.mst_active) {
		/* A live HPD needs no new edge after transient SST training failure. */
		dp->sst_recovery_attachment = dp->attachment;
		msm_dp_display_queue_sst_recovery(dp);
	}
	return ret;
}

static int msm_dp_hpd_plug_handle(struct msm_dp_display_private *dp)
{
	guard(mutex)(&dp->plugged_lock);
	return msm_dp_hpd_plug_retry_locked(dp);
}

static void msm_dp_display_handle_plugged_change(struct msm_dp *msm_dp_display,
		bool plugged)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display,
			struct msm_dp_display_private, msm_dp_display);

	/* notify audio subsystem only if sink supports audio */
	if (READ_ONCE(dp->audio_supported))
		drm_connector_hdmi_audio_plugged_notify(msm_dp_display->connector,
							plugged);
}

bool msm_dp_display_is_plugged(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display,
			  struct msm_dp_display_private, msm_dp_display);

	return READ_ONCE(dp->plugged);
}

static int msm_dp_hpd_unplug_handle(struct msm_dp_display_private *dp)
{
	struct platform_device *pdev = dp->msm_dp_display.pdev;

	dp->panel->video_test = false;

	drm_dbg_dp(dp->drm_dev, "Before, type=%d sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	guard(mutex)(&dp->plugged_lock);
	cancel_delayed_work(&dp->sst_recovery_work);
	dp->sst_recovery_attempts = 0;
	msm_dp_aux_enable_xfers(dp->aux, false);
	if (!dp->plugged) {
		if (dp->sst_link_unavailable) {
			WRITE_ONCE(dp->attachment, dp->attachment + 1);
			WRITE_ONCE(dp->sst_link_unavailable, false);
		}
		return 0;
	}

	WRITE_ONCE(dp->attachment, dp->attachment + 1);
	/* DRM clears the connector EDID under its locks on a disconnected probe. */
	drm_edid_free(dp->cached_edid);
	dp->cached_edid = NULL;
	scoped_guard(mutex, &dp->cec_lock) {
		if (dp->cec_registered)
			drm_dp_cec_unset_edid(dp->aux);
	}

	/* An active stream still needs its final idle completion. */
	if (!READ_ONCE(dp->stream_pm_active))
		msm_dp_display_set_detached(dp, true);

	/*
	 * A zero downstream count can precede the final stream disable.
	 * On SM7675 the stream owns the PHY until unprepare, including
	 * the interval between link power-off and reference release.
	 */
	if (msm_dp_display_uses_idle_aux(dp)) {
		if (!READ_ONCE(dp->stream_pm_active))
			msm_dp_display_host_phy_exit(dp);
	} else if (!dp->link->sink_count ||
		   (!READ_ONCE(dp->stream_pm_active) && dp->msm_dp_display.mst_active)) {
		msm_dp_display_host_phy_exit(dp);
	}

	/*
	 * We don't need separate work for disconnect as
	 * connect/attention interrupts are disabled
	 */
	if (!dp->msm_dp_display.is_edp)
		drm_dp_set_subconnector_property(dp->msm_dp_display.connector,
						 connector_status_disconnected,
						 dp->panel->dpcd,
						 dp->panel->downstream_ports);

	if (dp->msm_dp_display.mst_active) {
		msm_dp_mst_display_set_mgr_state(&dp->msm_dp_display, false);
		dp->msm_dp_display.mst_active = false;
	}
	dp->sink_mst_capable = false;

	/* signal the disconnect event early to ensure proper teardown */
	msm_dp_display_handle_plugged_change(&dp->msm_dp_display, false);

	drm_dbg_dp(dp->drm_dev, "After, type=%d, sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	if (dp->plugged) {
		pm_runtime_put_sync(&pdev->dev);
		dp->plugged = false;
		dp->link_failed = false;
		dp->link_status_notified = false;
		WRITE_ONCE(dp->sst_link_unavailable, false);
		dp->dsc_policy_changed = false;
	}

	return 0;
}

static bool msm_dp_use_sst_status(struct msm_dp_display_private *dp)
{
	/* Keep discovery, downstream MST and embedded panel handling intact. */
	return msm_dp_display_uses_idle_aux(dp) && READ_ONCE(dp->plugged) &&
	       !READ_ONCE(dp->sink_mst_capable) &&
	       READ_ONCE(dp->panel->dpcd[DP_DPCD_REV]) &&
	       !READ_ONCE(dp->panel->dpcd[DP_EDP_CONFIGURATION_CAP]) &&
	       !READ_ONCE(dp->panel->psr_cap.version);
}

static int msm_dp_irq_hpd_handle(struct msm_dp_display_private *dp)
{
	u32 sink_request;
	int rc = 0;
	struct msm_dp *msm_dp_display = &dp->msm_dp_display;

	/* irq_hpd can happen at either connected or disconnected state */
	drm_dbg_dp(dp->drm_dev, "Before, type=%d, sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	if (msm_dp_display->mst_active) {
		msm_dp_mst_display_hpd_irq(&dp->msm_dp_display);
		return 0;
	}
	scoped_guard(mutex, &dp->cec_lock) {
		if (dp->cec_registered)
			drm_dp_cec_irq(dp->aux);
	}

	/* check for any test request issued by sink */
	rc = msm_dp_link_process_request(dp->link, msm_dp_use_sst_status(dp));
	if (!rc) {
		sink_request = dp->link->sink_request;
		drm_dbg_dp(dp->drm_dev, "sink_request=%d\n", sink_request);
		if (sink_request & DS_PORT_STATUS_CHANGED) {
			scoped_guard(mutex, &dp->plugged_lock) {
				if (dp->plugged)
					rc = msm_dp_display_process_hpd_high(dp);
			}
		} else {
			rc = msm_dp_display_handle_irq_hpd(dp);
		}
	}

	drm_dbg_dp(dp->drm_dev, "After, type=%d, sink_count=%d\n",
			dp->msm_dp_display.connector_type,
			dp->link->sink_count);

	return rc;
}

struct msm_dp_panel *msm_dp_display_get_panel(struct msm_dp *msm_dp_display,
					      enum msm_dp_stream_id stream_id)
{
	struct msm_dp_display_private *dp;
	struct msm_dp_panel *dp_panel;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (stream_id >= msm_dp_ctrl_get_stream_cnt(dp->ctrl)) {
		DRM_ERROR("invalid stream_id %d\n", stream_id);
		return NULL;
	}

	dp_panel = msm_dp_panel_get(&dp->msm_dp_display.pdev->dev, dp->aux, dp->link,
				    dp->link_base, dp->mst2link_base, dp->mst3link_base,
				    dp->pixel_base[stream_id]);

	if (IS_ERR(dp_panel)) {
		DRM_ERROR("failed to initialize panel\n");
		return NULL;
	}

	dp_panel->stream_id = stream_id;

	return dp_panel;
}

static void msm_dp_display_deinit_sub_modules(struct msm_dp_display_private *dp)
{
	msm_dp_audio_put(dp->audio);
	msm_dp_aux_put(dp->aux);
}

static int msm_dp_init_sub_modules(struct msm_dp_display_private *dp)
{
	int rc = 0;
	struct device *dev = &dp->msm_dp_display.pdev->dev;
	struct phy *phy;

	phy = devm_phy_get(dev, "dp");
	if (IS_ERR(phy))
		return PTR_ERR(phy);

	rc = phy_set_mode_ext(phy, PHY_MODE_DP,
			      dp->msm_dp_display.is_edp ? PHY_SUBMODE_EDP : PHY_SUBMODE_DP);
	if (rc) {
		DRM_ERROR("failed to set phy submode, rc = %d\n", rc);
		goto error;
	}

	dp->aux = msm_dp_aux_get(dev, phy, dp->msm_dp_display.is_edp, dp->aux_base);
	if (IS_ERR(dp->aux)) {
		rc = PTR_ERR(dp->aux);
		DRM_ERROR("failed to initialize aux, rc = %d\n", rc);
		dp->aux = NULL;
		goto error;
	}

	dp->link = msm_dp_link_get(dev, dp->aux);
	if (IS_ERR(dp->link)) {
		rc = PTR_ERR(dp->link);
		DRM_ERROR("failed to initialize link, rc = %d\n", rc);
		dp->link = NULL;
		goto error_link;
	}

	dp->panel = msm_dp_panel_get(dev, dp->aux, dp->link, dp->link_base,
				     dp->mst2link_base, dp->mst3link_base, dp->pixel_base[0]);
	if (IS_ERR(dp->panel)) {
		rc = PTR_ERR(dp->panel);
		DRM_ERROR("failed to initialize panel, rc = %d\n", rc);
		dp->panel = NULL;
		goto error_link;
	}

	dp->ctrl = msm_dp_ctrl_get(dev, dp->link, dp->aux,
			       phy, dp->ahb_base, dp->link_base,
			       dp->mst2link_base, dp->mst3link_base);
	if (IS_ERR(dp->ctrl)) {
		rc = PTR_ERR(dp->ctrl);
		DRM_ERROR("failed to initialize ctrl, rc = %d\n", rc);
		dp->ctrl = NULL;
		goto error_link;
	}

	dp->audio = msm_dp_audio_get(dp->msm_dp_display.pdev, dp->link_base);
	if (IS_ERR(dp->audio)) {
		rc = PTR_ERR(dp->audio);
		pr_err("failed to initialize audio, rc = %d\n", rc);
		dp->audio = NULL;
		goto error_link;
	}

	return rc;

error_link:
	msm_dp_aux_put(dp->aux);
error:
	return rc;
}

unsigned int msm_dp_output_bpc(const struct msm_dp *dp,
			       const struct drm_display_mode *mode)
{
	const struct msm_dp_display_private *display;
	unsigned int bpc, pclk;
	if (!dp || !dp->connector || !mode)
		return 8;
	if (dp->mst_active)
		return 8;
	display = container_of(dp, struct msm_dp_display_private, msm_dp_display);
	if (display->panel->video_test)
		return msm_dp_link_bit_depth_to_bpp(display->link->test_video.test_bit_depth) / 3;
	if (display->panel->dsc.dsc.bits_per_pixel)
		return display->panel->dsc.dsc.bits_per_component;
	bpc = dp->connector->display_info.bpc ?: 8;
	if (dp->connector->state && dp->connector->state->max_requested_bpc)
		bpc = min_t(unsigned int, bpc, dp->connector->state->max_requested_bpc);
	bpc = bpc >= 10 ? 10 : bpc >= 8 ? 8 : 6;
	pclk = mode->clock;
	if (drm_mode_is_420_only(&dp->connector->display_info, mode))
		pclk /= 2;
	return msm_dp_panel_get_mode_bpp(display->panel, bpc * 3, pclk) / 3;
}

static int msm_dp_display_set_mode(struct msm_dp *msm_dp_display,
				   const struct drm_display_mode *adjusted_mode,
				   struct msm_dp_panel *msm_dp_panel,
				   const struct msm_dp_bridge_state *color)
{
	struct msm_dp_display_private *dp;
	bool mst = msm_dp_display->mst_active;
	u32 bpp;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (mst) {
		bpp = msm_dp_mst_output_bpc(msm_dp_display, msm_dp_panel->connector) * 3;
		if (bpp != 24 && bpp != 30)
			return -EINVAL;
	} else if (msm_dp_display_check_video_test(msm_dp_display))
		bpp = msm_dp_display_get_test_bpp(msm_dp_display);
	else if (of_device_is_compatible(msm_dp_display->pdev->dev.of_node, "qcom,sm7675-dp"))
		bpp = msm_dp_output_bpc(msm_dp_display, adjusted_mode) * 3;
	else
		bpp = msm_dp_panel->connector->display_info.bpc * 3;
	if (color && color->bpp)
		bpp = color->bpp;

	msm_dp_panel_init_panel_info(msm_dp_panel, adjusted_mode, bpp ? bpp : 24, mst);
	if (color) {
		msm_dp_panel->dsc = color->dsc;
		msm_dp_panel->msm_dp_mode.bpp = color->bpp;
		msm_dp_panel->msm_dp_mode.pixel_format = color->pixel_format;
	}
	if (color) {
		dp->color_needs_flush = true;
		if (color->hdr_enabled)
			msm_dp_panel->video_test = false;
		WRITE_ONCE(msm_dp_panel->hdr_active, color->hdr_enabled);
	}

	/* populate wide_bus_support to different layers */
	dp->ctrl->wide_bus_en = dp->wide_bus_supported &&
		msm_dp_panel->msm_dp_mode.pixel_format != DP_PIXELFORMAT_YUV420;
	return 0;
}

int msm_dp_display_prepare_link(struct msm_dp *msm_dp_display, u8 mst_fec_cap)
{
	struct msm_dp_display_private *dp;
	int rc = 0;
	bool force_link_train = false;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	drm_dbg_dp(dp->drm_dev, "sink_count=%d\n", dp->link->sink_count);

	if (msm_dp_display->is_edp) {
		rc = msm_dp_hpd_plug_handle(dp);
		if (rc)
			return rc;
	} else if (!READ_ONCE(dp->plugged) || READ_ONCE(dp->sst_link_unavailable)) {
		return -ENOTCONN;
	}

	if (msm_dp_display->link_ready)
		return 0;

	rc = pm_runtime_resume_and_get(&msm_dp_display->pdev->dev);
	if (rc) {
		DRM_ERROR("failed to pm_runtime_resume\n");
		return rc;
	}
	WRITE_ONCE(dp->stream_pm_active, true);

	if (dp->link->sink_count == 0) {
		rc = -ENOTCONN;
		goto failed;
	}

	if (!msm_dp_display->active_stream_cnt) {
		bool firmware_hpd = msm_dp_display_uses_idle_aux(dp) &&
			!msm_dp_display->mst_active &&
			!(dp->link->sink_request &
			  (DP_TEST_LINK_TRAINING | DP_TEST_LINK_PHY_TEST_PATTERN));

		rc = msm_dp_display_host_phy_init(dp);
		if (rc < 0)
			goto failed;

		dp->stream_link_attempted = true;
		rc = msm_dp_ctrl_on_link(dp->ctrl, dp->panel, mst_fec_cap, firmware_hpd);
		if (rc) {
			DRM_ERROR("Failed link training (rc=%d)\n", rc);
			goto failed;
		}

		/*
		 * Cliffs HBR3 can reuse freshly checked channel EQ on SST and
		 * on the fitted MST path after FEC has been prepared as needed.
		 * The stream helper retrains if the live receiver check fails.
		 */
		force_link_train = dp->link->link_params.rate != 810000 ||
			!of_device_is_compatible(msm_dp_display->pdev->dev.of_node,
						 "qcom,sm7675-dp") ||
			(msm_dp_display->mst_active && !msm_dp_display->mst_lid_policy);
	}

	rc = msm_dp_ctrl_prepare_stream_on(dp->ctrl, dp->panel, force_link_train);
	if (rc)
		goto failed;
	if ((msm_dp_display->mst_active ||
	     of_device_is_compatible(msm_dp_display->pdev->dev.of_node, "qcom,sm7675-dp")) &&
	    (dp->link->link_params.rate < dp->link->link_caps.rate ||
	     dp->link->link_params.num_lanes < dp->link->link_caps.num_lanes)) {
		scoped_guard(mutex, &dp->plugged_lock) {
			dp->link->link_caps.rate = dp->link->link_params.rate;
			dp->link->link_caps.num_lanes = dp->link->link_params.num_lanes;
			/* A strictly smaller budget permits one fresh bounded retry. */
			dp->link_status_notified = false;
		}
		rc = -EAGAIN;
		goto failed;
	}
	msm_dp_display->link_ready = true;
	return 0;

failed:
	msm_dp_display_unprepare(msm_dp_display);
	return rc;
}

static int msm_dp_display_enable(struct msm_dp_display_private *dp,
				 struct msm_dp_panel *msm_dp_panel,
				 const struct msm_dp_bridge_state *state, u8 mst_fec)
{
	int rc = 0;
	struct msm_dp *msm_dp_display = &dp->msm_dp_display;

	drm_dbg_dp(dp->drm_dev, "sink_count=%d\n", dp->link->sink_count);
	if (msm_dp_panel->stream_active)
		return 0;
	rc = msm_dp_ctrl_on_stream(dp->ctrl, msm_dp_panel, state, msm_dp_display->mst_active,
				   mst_fec);
	if (!rc) {
		msm_dp_panel->stream_active = true;
		msm_dp_display->active_stream_cnt++;
	} else {
		msm_dp_ctrl_off_pixel_clk(dp->ctrl, msm_dp_panel);
	}

	return rc;
}

static int msm_dp_display_post_enable(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;
	u32 rate;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	rate = dp->link->link_params.rate;

	if (READ_ONCE(dp->audio_supported)) {
		dp->audio->bw_code = drm_dp_link_rate_to_bw_code(rate);
		dp->audio->lane_count = dp->link->link_params.num_lanes;
	}

	/* signal the connect event late to synchronize video and display */
	msm_dp_display_handle_plugged_change(msm_dp_display, true);

	if (msm_dp_display->psr_supported)
		msm_dp_ctrl_config_psr(dp->ctrl, dp->panel);

	return 0;
}

static void msm_dp_display_audio_notify_disable(struct msm_dp_display_private *dp)
{
	struct msm_dp *msm_dp_display = &dp->msm_dp_display;

	/*
	 * Post-enable announces the jack before a PCM is opened. Balance
	 * that notification on a modeset or DPMS off with HPD still high.
	 * Unplug already notifies idle sinks in the HPD handler.
	 */
	if (msm_dp_display_is_plugged(msm_dp_display) ||
	    READ_ONCE(msm_dp_display->audio_enabled))
		msm_dp_display_handle_plugged_change(msm_dp_display, false);

	/* Only the audio engine needs to complete before clocks stop. */
	if (READ_ONCE(msm_dp_display->audio_enabled) &&
	    !wait_for_completion_timeout(&dp->audio_comp, HZ * 5))
		DRM_ERROR("audio comp timeout\n");

	msm_dp_display->audio_enabled = false;
}

static int msm_dp_display_disable(struct msm_dp_display_private *dp,
				  struct msm_dp_panel *msm_dp_panel)
{
	struct msm_dp *msm_dp_display = &dp->msm_dp_display;

	if (!msm_dp_panel->stream_active)
		return 0;
	msm_dp_ctrl_off_pixel_clk(dp->ctrl, msm_dp_panel);

	msm_dp_panel->stream_active = false;
	if (!WARN_ON_ONCE(!msm_dp_display->active_stream_cnt))
		msm_dp_display->active_stream_cnt--;

	drm_dbg_dp(dp->drm_dev, "sink count: %d\n", dp->link->sink_count);
	return 0;
}

int msm_dp_display_set_stream_info(struct msm_dp *msm_dp_display, struct msm_dp_panel *panel,
				   u32 start_slot, u32 num_slots, u32 pbn)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	msm_dp_ctrl_set_mst_channel_info(dp->ctrl, panel->stream_id, start_slot, num_slots, pbn);

	return 0;
}

/*
 * Use dual-format CTA modes without taking a DSC pair when RGB exceeds
 * the link budget. The sink and any downstream converter must both admit
 * 4:2:0. Keep this fallback at eight bits per component.
 */
static bool msm_dp_sdr_420_fallback(const struct msm_dp_display_private *dp,
				   const struct drm_display_info *info,
				   const struct drm_display_mode *mode)
{
	const struct msm_dp_panel *panel = dp->panel;
	const struct msm_dp_link_info *link = &dp->link->link_caps;

	if (dp->msm_dp_display.is_edp || dp->msm_dp_display.mst_active ||
	    !dp->msm_dp_display.bridge ||
	    !dp->msm_dp_display.bridge->ycbcr_420_allowed ||
	    !of_device_is_compatible(dp->msm_dp_display.pdev->dev.of_node, "qcom,sm7675-dp") ||
	    READ_ONCE(panel->dsc_force) || !dp->link->vsc_sdp_supported ||
	    !drm_mode_is_420_also(info, mode))
		return false;

	if (drm_dp_is_branch(panel->dpcd) &&
	    ((panel->dpcd[DP_DOWN_STREAM_PORT_COUNT] & DP_PORT_COUNT_MASK) != 1 ||
	     !drm_dp_downstream_420_passthrough(panel->dpcd, panel->downstream_ports)))
		return false;

	return msm_dp_utils_link_fits(mode->clock, 24, link->rate, link->num_lanes, true) &&
	       msm_dp_utils_tmds_fits(mode->clock, 24,
				     info->is_hdmi ? info->max_tmds_clock : 0, true);
}

static bool msm_dp_sdr_422_fallback(const struct msm_dp_display_private *dp,
				   const struct drm_display_info *info,
				   const struct drm_display_mode *mode)
{
	const struct msm_dp *display = &dp->msm_dp_display;
	const struct msm_dp_link_info *link = &dp->link->link_caps;

	/* Scope CDM and TX packing to the Cliffs native SST path. */
	if (display->is_edp || display->mst_active || !dp->wide_bus_supported ||
	    !display->bridge || !display->bridge->ycbcr_420_allowed ||
	    !of_device_is_compatible(display->pdev->dev.of_node, "qcom,sm7675-dp") ||
	    READ_ONCE(dp->panel->dsc_force) || drm_dp_is_branch(dp->panel->dpcd) ||
	    !dp->link->vsc_sdp_supported ||
	    !(info->color_formats & BIT(DRM_OUTPUT_COLOR_FORMAT_YCBCR422)) ||
	    (info->bpc && info->bpc < 8) || mode->hdisplay % 2 ||
	    (mode->flags & DRM_MODE_FLAG_INTERLACE))
		return false;

	return msm_dp_utils_link_fits(mode->clock, 16, link->rate, link->num_lanes, false) &&
	       msm_dp_utils_tmds_fits(mode->clock, 24,
				     info->is_hdmi ? info->max_tmds_clock : 0, false);
}

/**
 * msm_dp_display_mode_valid - callback to determine if specified mode is valid
 * @dp: Pointer to dp display structure
 * @info: display info
 * @mode: Pointer to drm mode structure
 * Returns: Validity status for specified mode
 */
enum drm_mode_status msm_dp_display_mode_valid(struct msm_dp *dp,
					       const struct drm_display_info *info,
					       const struct drm_display_mode *mode)
{
	const u32 num_components = 3, default_bpp = 24;
	struct msm_dp_display_private *msm_dp_display;
	struct msm_dp_link_info *link_info;
	u32 mode_rate_khz = 0, supported_rate_khz = 0, mode_bpp = 0;
	int mode_pclk_khz = mode->clock;
	int link_pclk_khz;
	bool is_yuv_420;

	if (!dp || !mode_pclk_khz || !dp->connector) {
		DRM_ERROR("invalid params\n");
		return -EINVAL;
	}

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);
	link_info = &msm_dp_display->link->link_caps;

	is_yuv_420 = drm_mode_is_420_only(info, mode);
	if (dp->mst_active && (is_yuv_420 || (info->bpc && info->bpc < 8)))
		return MODE_BAD;

	/*
	 * YUV 420 is carried over DP by signalling the colorimetry through a
	 * VSC SDP, so a 420-only mode cannot be driven without VSC SDP support.
	 */
	if (is_yuv_420 && !msm_dp_display->link->vsc_sdp_supported)
		return MODE_NO_420;

	link_pclk_khz = is_yuv_420 ? mode_pclk_khz / 2 : mode_pclk_khz;

	if (is_yuv_420 || msm_dp_display->wide_bus_supported)
		mode_pclk_khz /= 2;

	if (mode_pclk_khz > DP_MAX_PIXEL_CLK_KHZ)
		return MODE_CLOCK_HIGH;
	if (!is_yuv_420 &&
	    (msm_dp_sdr_420_fallback(msm_dp_display, info, mode) ||
	     msm_dp_sdr_422_fallback(msm_dp_display, info, mode)))
		return MODE_OK;
	if (msm_dp_display->panel->dsc_requested &&
	    !READ_ONCE(msm_dp_display->panel->dsc_failed) &&
	    !dp->mst_active && !is_yuv_420 && msm_dp_display->wide_bus_supported) {
		struct msm_dp_dsc_config config;

		if (info->is_hdmi &&
		    !msm_dp_utils_tmds_fits(mode->clock, 24, info->max_tmds_clock, false))
			return MODE_CLOCK_HIGH;
		if (!msm_dp_dsc_prepare(msm_dp_display->panel->dsc_dpcd,
			msm_dp_display->panel->fec_cap, mode, 8,
			link_info->rate, link_info->num_lanes, &config))
			return MODE_OK;
	}

	mode_bpp = dp->mst_active ? 24 : info->bpc * num_components;
	if (!mode_bpp)
		mode_bpp = default_bpp;

	mode_bpp = msm_dp_panel_get_mode_bpp(msm_dp_display->panel,
			mode_bpp, link_pclk_khz);

	mode_rate_khz = link_pclk_khz * mode_bpp;
	supported_rate_khz = link_info->num_lanes * link_info->rate * 8;

	if (mode_rate_khz > supported_rate_khz)
		return MODE_BAD;

	return MODE_OK;
}

int msm_dp_display_get_modes(struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display;
	struct drm_connector *connector;
	int ret;

	if (!dp) {
		DRM_ERROR("invalid params\n");
		return 0;
	}

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);
	connector = msm_dp_display->panel->connector;

	if (dp->is_edp)
		return drm_edid_connector_add_modes(connector);

	guard(mutex)(&msm_dp_display->plugged_lock);
	if (!msm_dp_display->plugged || msm_dp_display->sst_link_unavailable) {
		drm_edid_connector_update(connector, NULL);
		return 0;
	}

	ret = drm_edid_connector_update(connector, msm_dp_display->cached_edid);
	if (ret)
		return 0;

	WRITE_ONCE(msm_dp_display->audio_supported, connector->display_info.has_audio);
	scoped_guard(mutex, &msm_dp_display->cec_lock) {
		if (msm_dp_display->cec_registered) {
			if (msm_dp_display->cached_edid)
				drm_dp_cec_attach(msm_dp_display->aux,
						  connector->display_info.source_physical_address);
			else
				drm_dp_cec_unset_edid(msm_dp_display->aux);
		}
	}

	return drm_edid_connector_add_modes(connector);
}

bool msm_dp_display_check_video_test(struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display;

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);

	return msm_dp_display->panel->video_test;
}

int msm_dp_display_get_test_bpp(struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display;

	if (!dp) {
		DRM_ERROR("invalid params\n");
		return 0;
	}

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);

	return msm_dp_link_bit_depth_to_bpp(
		msm_dp_display->link->test_video.test_bit_depth);
}

void msm_dp_snapshot(struct msm_disp_state *disp_state, struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display;

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);

	/*
	 * if we are reading registers we need the link clocks to be on
	 * however till DP cable is connected this will not happen as we
	 * do not know the resolution to power up with. Hence check the
	 * active_stream_cnt status before dumping DP registers to avoid crash due
	 * to unclocked access
	 */
	if (!dp->active_stream_cnt)
		return;

	msm_disp_snapshot_add_block(disp_state, msm_dp_display->ahb_len,
				    msm_dp_display->ahb_base, "dp_ahb");
	msm_disp_snapshot_add_block(disp_state, msm_dp_display->aux_len,
				    msm_dp_display->aux_base, "dp_aux");
	msm_disp_snapshot_add_block(disp_state, msm_dp_display->link_len,
				    msm_dp_display->link_base, "dp_link");
	if (msm_dp_display->mst2link_base)
		msm_disp_snapshot_add_block(disp_state, msm_dp_display->mst2link_len,
					    msm_dp_display->mst2link_base, "dp_mst2link");
	if (msm_dp_display->mst3link_base)
		msm_disp_snapshot_add_block(disp_state, msm_dp_display->mst3link_len,
					    msm_dp_display->mst3link_base, "dp_mst3link");

	for (int i = 0; i < DP_STREAM_MAX; i++) {
		if (!msm_dp_ctrl_stream_clks_on(msm_dp_display->ctrl, i))
			continue;
		msm_disp_snapshot_add_block(disp_state, msm_dp_display->pixel_len[i],
					    msm_dp_display->pixel_base[i], "dp_p%d", i);
	}
}

void msm_dp_display_set_psr(struct msm_dp *msm_dp_display, bool enter)
{
	struct msm_dp_display_private *dp;

	if (!msm_dp_display) {
		DRM_ERROR("invalid params\n");
		return;
	}

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);
	msm_dp_ctrl_set_psr(dp->ctrl, dp->panel, enter);
}

/**
 * msm_dp_bridge_detect - callback to determine if connector is connected
 *
 * @bridge: Pointer to drm bridge structure
 * @connector: Pointer to drm connector structure
 *
 * Returns: where there is a display connected to the DPTX (returning
 * disconnected for branch devices without DP Sinks being connected).
 */
enum drm_connector_status msm_dp_bridge_detect(struct drm_bridge *bridge,
					       struct drm_connector *connector)
{
	struct msm_dp_bridge *msm_dp_bridge = to_dp_bridge(bridge);
	struct msm_dp *dp = msm_dp_bridge->msm_dp_display;
	int status = connector_status_disconnected;
	struct msm_dp_display_private *priv;
	u8 dpcd[DP_RECEIVER_CAP_SIZE];
	struct drm_dp_desc desc;
	bool phy_deinit;
	int ret;

	dp = to_dp_bridge(bridge)->msm_dp_display;

	priv = container_of(dp, struct msm_dp_display_private, msm_dp_display);

	guard(mutex)(&priv->plugged_lock);

	if ((msm_dp_display_uses_idle_aux(priv) && !priv->dsc_control_bound) ||
	    dp->mst_active || priv->sst_link_unavailable)
		return status;

	ret = pm_runtime_resume_and_get(&dp->pdev->dev);
	if (ret) {
		DRM_ERROR("failed to pm_runtime_resume\n");
		return status;
	}

	ret = msm_dp_display_host_phy_init(priv);
	if (ret < 0) {
		pm_runtime_put_sync(&dp->pdev->dev);
		return status;
	}
	phy_deinit = ret > 0;

	msm_dp_aux_enable_xfers(priv->aux, true);

	ret = msm_dp_aux_is_link_connected(priv->aux);
	DRM_DEBUG_DP("aux link status: %x\n", ret);
	if (!priv->plugged && !ret) {
		DRM_DEBUG_DP("aux not connected\n");
		goto put_pm;
	}

	ret = drm_dp_read_dpcd_caps(priv->aux, dpcd);
	if (ret) {
		DRM_DEBUG_DP("failed to read caps\n");
		goto put_pm;
	}

	ret = drm_dp_read_desc(priv->aux, &desc, drm_dp_is_branch(dpcd));
	if (ret) {
		DRM_DEBUG_DP("failed to read desc\n");
		goto put_pm;
	}

	/* The MST topology and its runtime PM reference belong to HPD. */
	if (msm_dp_ctrl_get_stream_cnt(priv->ctrl) > 1 &&
	    drm_dp_read_mst_cap(priv->aux, dpcd) == DRM_DP_MST)
		goto put_pm;

	status = connector_status_connected;
	if (drm_dp_read_sink_count_cap(connector, dpcd, &desc)) {
		int sink_count = drm_dp_read_sink_count(priv->aux);

		drm_dbg_dp(dp->drm_dev, "sink_count = %d\n", sink_count);

		if (sink_count <= 0)
			status = connector_status_disconnected;
	}

	/* A probe may discover an SST sink before the first transported HPD. */
	if (!priv->plugged && status == connector_status_connected &&
	    msm_dp_hpd_plug_retry_locked(priv))
		status = connector_status_disconnected;

put_pm:
	if (!priv->plugged && phy_deinit) {
		msm_dp_aux_enable_xfers(priv->aux, false);
		msm_dp_display_host_phy_exit(priv);
	}
	pm_runtime_put_sync(&dp->pdev->dev);

	return status;
}

static irqreturn_t msm_dp_display_irq_handler(int irq, void *dev_id)
{
	struct msm_dp_display_private *dp = dev_id;
	u32 hpd_isr_status;
	unsigned long flags;
	irqreturn_t ret = IRQ_HANDLED;
	bool hpd_irq_pending;

	hpd_isr_status = msm_dp_aux_get_hpd_intr_status(dp->aux);
	hpd_irq_pending = hpd_isr_status & DP_DP_HPD_INT_MASK;

	if (hpd_irq_pending)
		drm_dbg_dp(dp->drm_dev, "type=%d isr=0x%x\n",
			dp->msm_dp_display.connector_type, hpd_isr_status);

	spin_lock_irqsave(&dp->irq_thread_lock, flags);
	if (hpd_irq_pending)
		dp->hpd_isr_status |= hpd_isr_status;
	if (!dp->ctrl_irq_quiesced)
		ret |= msm_dp_ctrl_isr(dp->ctrl, dp->panel);
	spin_unlock_irqrestore(&dp->irq_thread_lock, flags);

	return hpd_irq_pending ? IRQ_WAKE_THREAD : ret;
}

static irqreturn_t msm_dp_display_irq_thread(int irq, void *dev_id)
{
	struct msm_dp_display_private *dp = dev_id;
	irqreturn_t ret = IRQ_NONE;
	unsigned long flags;
	u32 hpd_isr_status;

	spin_lock_irqsave(&dp->irq_thread_lock, flags);
	hpd_isr_status = dp->hpd_isr_status;
	dp->hpd_isr_status = 0;
	spin_unlock_irqrestore(&dp->irq_thread_lock, flags);

	if (hpd_isr_status & DP_DP_HPD_UNPLUG_INT_MASK)
		drm_bridge_hpd_notify(dp->msm_dp_display.bridge,
				      connector_status_disconnected);

	if (hpd_isr_status & DP_DP_HPD_PLUG_INT_MASK)
		drm_bridge_hpd_notify(dp->msm_dp_display.bridge,
				      connector_status_connected);

	if ((hpd_isr_status & DP_DP_IRQ_HPD_INT_MASK) &&
	    (!(hpd_isr_status & DP_DP_HPD_UNPLUG_INT_MASK) ||
	     (hpd_isr_status & DP_DP_HPD_PLUG_INT_MASK)))
		drm_bridge_hpd_notify_extra(dp->msm_dp_display.bridge,
					    connector_status_connected,
					    DRM_CONNECTOR_DP_IRQ_HPD);

	ret = IRQ_HANDLED;

	return ret;
}

static int msm_dp_display_request_irq(struct msm_dp_display_private *dp)
{
	int rc = 0;
	struct platform_device *pdev = dp->msm_dp_display.pdev;

	dp->irq = platform_get_irq(pdev, 0);
	if (dp->irq < 0) {
		DRM_ERROR("failed to get irq\n");
		return dp->irq;
	}

	spin_lock_init(&dp->irq_thread_lock);
	irq_set_status_flags(dp->irq, IRQ_NOAUTOEN);
	rc = devm_request_threaded_irq(&pdev->dev, dp->irq,
				       msm_dp_display_irq_handler,
				       msm_dp_display_irq_thread,
				       IRQ_TYPE_LEVEL_HIGH,
				       "dp_display_isr", dp);

	if (rc < 0) {
		DRM_ERROR("failed to request IRQ%u: %d\n",
				dp->irq, rc);
		return rc;
	}

	return 0;
}

static const struct msm_dp_desc *msm_dp_display_get_desc(struct platform_device *pdev)
{
	const struct msm_dp_desc *descs = of_device_get_match_data(&pdev->dev);
	struct resource *res;
	int i;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return NULL;

	for (i = 0; i < descs[i].io_start; i++) {
		if (descs[i].io_start == res->start)
			return &descs[i];
	}

	dev_err(&pdev->dev, "unknown displayport instance\n");
	return NULL;
}

static int msm_dp_display_probe_tail(struct device *dev)
{
	struct msm_dp *dp = dev_get_drvdata(dev);
	int ret;

	/*
	 * External bridges are mandatory for eDP interfaces: one has to
	 * provide at least an eDP panel (which gets wrapped into panel-bridge).
	 *
	 * For DisplayPort interfaces external bridges are optional, so
	 * silently ignore an error if one is not present (-ENODEV).
	 */
	dp->next_bridge = devm_drm_of_get_bridge(&dp->pdev->dev, dp->pdev->dev.of_node, 1, 0);
	if (IS_ERR(dp->next_bridge)) {
		ret = PTR_ERR(dp->next_bridge);
		dp->next_bridge = NULL;
		if (dp->is_edp || ret != -ENODEV)
			return ret;
	}

	ret = component_add(dev, &msm_dp_display_comp_ops);
	if (ret)
		DRM_ERROR("component add failed, rc=%d\n", ret);

	return ret;
}

static int msm_dp_auxbus_done_probe(struct drm_dp_aux *aux)
{
	return msm_dp_display_probe_tail(aux->dev);
}

static int msm_dp_display_get_connector_type(struct platform_device *pdev,
					 const struct msm_dp_desc *desc)
{
	struct device_node *node = pdev->dev.of_node;
	struct device_node *aux_bus = of_get_child_by_name(node, "aux-bus");
	struct device_node *panel = of_get_child_by_name(aux_bus, "panel");
	int connector_type;

	if (panel)
		connector_type = DRM_MODE_CONNECTOR_eDP;
	else
		connector_type = DRM_MODE_SUBCONNECTOR_DisplayPort;

	of_node_put(panel);
	of_node_put(aux_bus);

	return connector_type;
}

static void __iomem *msm_dp_ioremap(struct platform_device *pdev, int idx, size_t *len)
{
	struct resource *res;
	void __iomem *base;

	base = devm_platform_get_and_ioremap_resource(pdev, idx, &res);
	if (!IS_ERR(base))
		*len = resource_size(res);

	return base;
}

static void __iomem *msm_dp_ioremap_optional(struct platform_device *pdev,
					     int idx, size_t *len)
{
	struct resource *res;
	void __iomem *base;

	if (len)
		*len = 0;

	res = platform_get_resource(pdev, IORESOURCE_MEM, idx);
	if (!res)
		return NULL;

	base = devm_ioremap_resource(&pdev->dev, res);
	if (!IS_ERR(base))
		*len = resource_size(res);

	return base;
}

#define DP_DEFAULT_AHB_OFFSET	0x0000
#define DP_DEFAULT_AHB_SIZE	0x0200
#define DP_DEFAULT_AUX_OFFSET	0x0200
#define DP_DEFAULT_AUX_SIZE	0x0200
#define DP_DEFAULT_LINK_OFFSET	0x0400
#define DP_DEFAULT_LINK_SIZE	0x0C00
#define DP_DEFAULT_P0_OFFSET	0x1000
#define DP_DEFAULT_P0_SIZE	0x0400

static int msm_dp_display_get_io(struct msm_dp_display_private *display)
{
	struct platform_device *pdev = display->msm_dp_display.pdev;
	int i;

	display->ahb_base = msm_dp_ioremap(pdev, 0, &display->ahb_len);
	if (IS_ERR(display->ahb_base))
		return PTR_ERR(display->ahb_base);

	display->aux_base = msm_dp_ioremap(pdev, 1, &display->aux_len);
	if (IS_ERR(display->aux_base)) {
		if (display->aux_base != ERR_PTR(-EINVAL)) {
			DRM_ERROR("unable to remap aux region: %pe\n", display->aux_base);
			return PTR_ERR(display->aux_base);
		}

		/*
		 * The initial binding had a single reg, but in order to
		 * support variation in the sub-region sizes this was split.
		 * msm_dp_ioremap() will fail with -EINVAL here if only a single
		 * reg is specified, so fill in the sub-region offsets and
		 * lengths based on this single region.
		 */
		if (display->ahb_len < DP_DEFAULT_P0_OFFSET + DP_DEFAULT_P0_SIZE) {
			DRM_ERROR("legacy memory region not large enough\n");
			return -EINVAL;
		}

		display->ahb_len = DP_DEFAULT_AHB_SIZE;
		display->aux_base = display->ahb_base + DP_DEFAULT_AUX_OFFSET;
		display->aux_len = DP_DEFAULT_AUX_SIZE;
		display->link_base = display->ahb_base + DP_DEFAULT_LINK_OFFSET;
		display->link_len = DP_DEFAULT_LINK_SIZE;
		display->pixel_base[0] = display->ahb_base + DP_DEFAULT_P0_OFFSET;
		display->pixel_len[DP_STREAM_0] = DP_DEFAULT_P0_SIZE;

		return 0;
	}

	display->link_base = msm_dp_ioremap(pdev, 2, &display->link_len);
	if (IS_ERR(display->link_base)) {
		DRM_ERROR("unable to remap link region: %pe\n", display->link_base);
		return PTR_ERR(display->link_base);
	}

	display->pixel_base[0] = msm_dp_ioremap(pdev, 3,
					  &display->pixel_len[DP_STREAM_0]);
	if (IS_ERR(display->pixel_base[0]))
		return PTR_ERR(display->pixel_base[0]);

	for (i = DP_STREAM_1; i < DP_STREAM_MAX; i++) {
		display->pixel_base[i] = msm_dp_ioremap_optional(pdev, i + 3,
							   &display->pixel_len[i]);
		if (IS_ERR(display->pixel_base[i]))
			return PTR_ERR(display->pixel_base[i]);
		if (!display->pixel_base[i])
			break;
	}

	display->mst2link_base = msm_dp_ioremap_optional(pdev, 7, &display->mst2link_len);
	if (IS_ERR(display->mst2link_base))
		return PTR_ERR(display->mst2link_base);

	display->mst3link_base = msm_dp_ioremap_optional(pdev, 8, &display->mst3link_len);
	if (IS_ERR(display->mst3link_base))
		return PTR_ERR(display->mst3link_base);

	return 0;
}

static ssize_t uke_dp_stream_state_show(struct device *dev,
					struct device_attribute *attr, char *buf)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	struct msm_dp_panel *panel = dp->panel;
	bool active, mst, dsc_active, dsc_counter_valid;
	unsigned int streams;

	/* Cached software state only: no runtime resume, AUX access or MMIO. */
	guard(mutex)(&dp->plugged_lock);
	streams = READ_ONCE(dp->msm_dp_display.active_stream_cnt);
	mst = READ_ONCE(dp->msm_dp_display.mst_active);
	/* Stream references can survive loss of the SST link until disable. */
	active = streams && dp->plugged &&
		(mst || (!dp->sst_link_unavailable && !dp->link_failed));
	/* Observe the published DSC parameters before reading their counters. */
	dsc_active = active && !mst && smp_load_acquire(&panel->dsc_active);
	dsc_counter_valid = dsc_active && READ_ONCE(panel->dsc_counter_valid);
	return sysfs_emit(buf,
		"version=1 active=%u lanes=%u rate_khz=%u bpp=%u max_lanes=%u max_rate_khz=%u source_max_lanes=%u sink_max_lanes=%u dpcd_revision=0x%02x vsc_supported=%u hw_revision=0x%x hdr_requested=%u mst_driver=%u lane_limit=%u dsc_requested=%u dsc_active=%u dsc_bpp_x16=%u dsc_slices=%u mst_active=%u mst_max_streams=%u active_streams=%u sink_mst_capable=%u negotiated_lanes=%u dsc_control=2 dsc_force=%u dsc_failed=%u dsc_fallbacks=%u dsc_last_error=%d dsc_counter_valid=%u dsc_uncorrected=%u\n",
		active, active ? READ_ONCE(dp->link->link_params.num_lanes) : 0,
		active ? READ_ONCE(dp->link->link_params.rate) : 0,
		active && !mst ? READ_ONCE(panel->msm_dp_mode.bpp) : 0,
		dp->link->link_caps.num_lanes, dp->link->link_caps.rate,
		dp->link->max_dp_lanes, drm_dp_max_lane_count(panel->dpcd), panel->dpcd[DP_DPCD_REV],
		dp->link->vsc_sdp_supported, panel->hw_revision,
		active && !mst && READ_ONCE(panel->hdr_active),
		!!dp->msm_dp_display.msm_dp_mst,
		panel->lane_limit, READ_ONCE(panel->dsc_requested),
		dsc_active,
		dsc_active ? READ_ONCE(panel->dsc.dsc.bits_per_pixel) : 0,
		dsc_active ? READ_ONCE(panel->dsc.dsc.slice_count) : 0,
		mst, msm_dp_ctrl_get_stream_cnt(dp->ctrl),
		streams, READ_ONCE(dp->sink_mst_capable),
		msm_dp_ctrl_get_lane_count(dp->ctrl), panel->dsc_force,
		panel->dsc_failed, panel->dsc_fallbacks, panel->dsc_last_error,
		dsc_counter_valid, dsc_counter_valid ? panel->dsc_uncorrected : 0);
}
static DEVICE_ATTR_RO(uke_dp_stream_state);

/* Cached attachment and stream state only. Never wake the link to sample it. */
static ssize_t uke_dp_pm_state_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);

	guard(mutex)(&dp->plugged_lock);
	return sysfs_emit(buf,
		"version=1 bound=%u attachment=%u plugged=%u stream_pm=%u streams=%u mst=%u unavailable=%u\n",
		dp->dsc_control_bound, dp->attachment, dp->plugged,
		READ_ONCE(dp->stream_pm_active), READ_ONCE(dp->msm_dp_display.active_stream_cnt),
		READ_ONCE(dp->msm_dp_display.mst_active), dp->sst_link_unavailable);
}
static DEVICE_ATTR_RO(uke_dp_pm_state);

static int msm_dp_display_set_lane_limit(struct msm_dp_display_private *dp,
				       unsigned int lanes)
{
	guard(mutex)(&dp->plugged_lock);
	if ((lanes != 1 && lanes != 2 && lanes != 4) || lanes > dp->link->max_dp_lanes)
		return -EINVAL;
	/* A policy change must not race sink discovery or disturb a live stream. */
	if (dp->plugged || READ_ONCE(dp->msm_dp_display.active_stream_cnt) ||
	    READ_ONCE(dp->stream_pm_active) || READ_ONCE(dp->stream_link_attempted))
		return -EBUSY;
	WRITE_ONCE(dp->panel->lane_limit, lanes);
	return 0;
}

static ssize_t uke_dp_lane_limit_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);

	guard(mutex)(&dp->plugged_lock);
	return sysfs_emit(buf, "%u\n", dp->panel->lane_limit);
}

static ssize_t uke_dp_lane_limit_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	unsigned int lanes;
	int ret;

	ret = kstrtouint(buf, 0, &lanes);
	if (ret)
		return ret;
	ret = msm_dp_display_set_lane_limit(dp, lanes);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(uke_dp_lane_limit);

static ssize_t uke_dp_dsc_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);

	guard(mutex)(&dp->plugged_lock);
	return sysfs_emit(buf, "%s\n", dp->panel->dsc_requested ?
		(dp->panel->dsc_force ? "1" : "auto") : "0");
}

static ssize_t uke_dp_dsc_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	struct drm_device *drm;
	bool enabled = false;
	bool automatic = sysfs_streq(buf, "auto");
	int ret = automatic ? 0 : kstrtobool(buf, &enabled);

	if (ret)
		return ret;
	scoped_guard(mutex, &dp->plugged_lock) {
		drm = dp->drm_dev;
		if (!dp->dsc_control_bound || !drm || !READ_ONCE(drm->registered))
			return -ENODEV;
		drm_dev_get(drm);
	}
	/* Publish policy between atomic checks; bridge states retain their own PPS. */
	drm_modeset_lock_all(drm);
	scoped_guard(mutex, &dp->plugged_lock) {
		if (!dp->dsc_control_bound || dp->drm_dev != drm || !READ_ONCE(drm->registered)) {
			ret = -ENODEV;
		} else if (dp->msm_dp_display.mst_active) {
			ret = -EBUSY;
		} else {
			dp->panel->dsc_requested = automatic || enabled;
			dp->panel->dsc_force = !automatic && enabled;
			dp->panel->dsc_failed = false;
			dp->panel->dsc_last_error = 0;
			dp->dsc_policy_changed = dp->plugged;
		}
	}
	drm_modeset_unlock_all(drm);
	drm_dev_put(drm);
	if (ret)
		return ret;
	if (READ_ONCE(dp->dsc_policy_changed))
		schedule_work(&dp->link_status_work);
	return count;
}
static DEVICE_ATTR_RW(uke_dp_dsc);

static int msm_dp_fec_set_selector(struct drm_dp_aux *aux, u8 config)
{
	u8 readback;
	int ret;

	ret = drm_dp_dpcd_write_byte(aux, DP_FEC_CONFIGURATION, config);
	if (ret)
		return ret;

	ret = drm_dp_dpcd_read_byte(aux, DP_FEC_CONFIGURATION, &readback);
	if (ret)
		return ret;

	return readback == config ? 0 : -EIO;
}

static int msm_dp_fec_sample_count(struct drm_dp_aux *aux, u8 config, int *count)
{
	u8 value[2];
	int ret;

	ret = msm_dp_fec_set_selector(aux, config);
	if (ret)
		return ret;

	ret = drm_dp_dpcd_read_data(aux, DP_FEC_ERROR_COUNT_LSB, value, sizeof(value));
	if (ret)
		return ret;
	if (value[1] & DP_FEC_ERR_COUNT_VALID)
		*count = value[0] | ((value[1] & DP_FEC_ERROR_COUNT_MASK) << 8);

	return 0;
}

static ssize_t uke_dp_fec_counters_show(struct device *dev,
					struct device_attribute *attr, char *buf)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	const u8 selector_mask = DP_FEC_ERR_COUNT_SEL_MASK | DP_FEC_LANE_SELECT_MASK;
	int ret, restore, len = 0;
	unsigned int lanes;
	u8 original, cap;

	/* Serialize with hotplug, DSC link health and stream disable. */
	guard(mutex)(&dp->plugged_lock);
	if (!dp->dsc_control_bound || !dp->plugged || dp->msm_dp_display.mst_active ||
	    !dp->msm_dp_display.active_stream_cnt || !smp_load_acquire(&dp->panel->dsc_active))
		return -ENODATA;

	cap = dp->panel->fec_cap;
	if (!(cap & (DP_FEC_CORR_BLK_ERROR_COUNT_CAP | DP_FEC_BIT_ERROR_COUNT_CAP)))
		return -EOPNOTSUPP;

	lanes = dp->link->link_params.num_lanes;
	if (lanes != 1 && lanes != 2 && lanes != 4)
		return -ENODATA;

	ret = drm_dp_dpcd_read_byte(dp->aux, DP_FEC_CONFIGURATION, &original);
	if (ret)
		return ret;
	/* A zero selector resets all hardware counters. */
	if (!(original & DP_FEC_READY) || !(original & DP_FEC_ERR_COUNT_SEL_MASK))
		return -ENODATA;

	for (unsigned int lane = 0; lane < lanes; lane++) {
		u8 config = (original & ~selector_mask) | lane * DP_FEC_LANE_1_SELECT;
		int corrected = -1, bits = -1;

		if (cap & DP_FEC_CORR_BLK_ERROR_COUNT_CAP) {
			ret = msm_dp_fec_sample_count(dp->aux, config | DP_FEC_CORR_BLK_ERROR_COUNT,
						      &corrected);
			if (ret)
				break;
		}

		if (cap & DP_FEC_BIT_ERROR_COUNT_CAP) {
			ret = msm_dp_fec_sample_count(dp->aux, config | DP_FEC_BIT_ERROR_COUNT,
						      &bits);
			if (ret)
				break;
		}

		len += sysfs_emit_at(buf, len, "lane=%u corrected_blocks=%d corrected_bits=%d\n",
				    lane, corrected, bits);
	}

	restore = msm_dp_fec_set_selector(dp->aux, original);
	if (restore)
		return restore;

	return ret ? ret : len;
}
static DEVICE_ATTR(uke_dp_fec_counters, 0400, uke_dp_fec_counters_show, NULL);

static struct attribute *uke_dp_stream_attrs[] = {
	&dev_attr_uke_dp_stream_state.attr,
	&dev_attr_uke_dp_pm_state.attr,
	&dev_attr_uke_dp_lane_limit.attr,
	&dev_attr_uke_dp_dsc.attr,
	&dev_attr_uke_dp_fec_counters.attr,
	NULL,
};
static const struct attribute_group uke_dp_stream_group = {
	.attrs = uke_dp_stream_attrs,
};

static void msm_dp_display_queue_sst_recovery(struct msm_dp_display_private *dp)
{
	lockdep_assert_held(&dp->plugged_lock);

	if (dp->sst_recovery_attempts < SST_RECOVERY_ATTEMPTS)
		schedule_delayed_work(&dp->sst_recovery_work,
			msecs_to_jiffies(SST_RECOVERY_DELAY_MS << dp->sst_recovery_attempts));
}

static void msm_dp_display_set_link_failure_locked(struct msm_dp_display_private *dp,
						    bool failed)
{
	lockdep_assert_held(&dp->plugged_lock);

	dp->link_failed = failed;
	if (failed && !dp->sst_link_unavailable && !dp->msm_dp_display.mst_active &&
	    dp->panel->dsc.dsc.bits_per_pixel &&
	    dp->panel->dsc_last_error != -EAGAIN &&
	    !dp->panel->dsc_failed) {
		dp->panel->dsc_failed = true;
		dp->panel->dsc_fallbacks++;
		dp->link_status_notified = false;
		drm_warn(dp->drm_dev, "DSC failed; retrying without compression\n");
	}
	if (failed)
		schedule_work(&dp->link_status_work);
	else {
		dp->link_status_notified = false;
		dp->sst_recovery_attempts = 0;
	}
}

void msm_dp_display_set_link_failure(struct msm_dp *display, bool failed)
{
	struct msm_dp_display_private *dp =
		container_of(display, struct msm_dp_display_private, msm_dp_display);

	guard(mutex)(&dp->plugged_lock);
	msm_dp_display_set_link_failure_locked(dp, failed);
}

static void msm_dp_display_finish_failed_sst(struct msm_dp_display_private *dp,
					     u32 attachment, int rc, bool link_failed)
{
	guard(mutex)(&dp->plugged_lock);
	if (dp->attachment != attachment)
		return;

	/*
	 * A failed link setup has already exhausted controller retries.
	 * Stream failures can still use the normal DSC fallback and BAD-link
	 * recovery before isolating the attachment.
	 */
	if (msm_dp_display_sst_transport_failure(rc) && msm_dp_display_uses_idle_aux(dp) &&
	    dp->plugged && !dp->msm_dp_display.mst_active && !dp->sst_link_unavailable &&
	    (link_failed || (dp->link_failed && dp->link_status_notified &&
			     (!dp->panel->dsc.dsc.bits_per_pixel || dp->panel->dsc_failed)))) {
		WRITE_ONCE(dp->sst_link_unavailable, true);
		dp->link_status_notified = false;
		dp->sst_recovery_attachment = attachment;
		msm_dp_display_queue_sst_recovery(dp);
	}
	msm_dp_display_set_link_failure_locked(dp, true);
}

static void msm_dp_display_link_status_work(struct work_struct *work)
{
	struct msm_dp_display_private *dp = container_of(work,
		struct msm_dp_display_private, link_status_work);
	struct drm_connector *connector = dp->msm_dp_display.connector;
	bool mst, notify, unavailable;

	scoped_guard(mutex, &dp->plugged_lock) {
		if (!dp->dsc_control_bound ||
		    (!dp->link_failed && !dp->dsc_policy_changed) || !dp->plugged || !connector)
			return;
		notify = dp->dsc_policy_changed || !dp->link_status_notified;
		dp->dsc_policy_changed = false;
		dp->link_status_notified = true;
		mst = dp->msm_dp_display.mst_active;
		unavailable = dp->sst_link_unavailable;
	}
	if (mst) {
		msm_dp_mst_report_link_failure(&dp->msm_dp_display, notify);
		return;
	}
	if (!notify)
		return;

	/* This helper takes connection_mutex; never hold plugged_lock here. */
	if (!unavailable)
		drm_connector_set_link_status_property(connector, DRM_MODE_LINK_STATUS_BAD);
	drm_kms_helper_connector_hotplug_event(connector);
}

static void msm_dp_display_sst_recovery_work(struct work_struct *work)
{
	struct msm_dp_display_private *dp = container_of(to_delayed_work(work),
		struct msm_dp_display_private, sst_recovery_work);
	struct drm_connector *connector = dp->msm_dp_display.connector;
	struct device *dev = &dp->msm_dp_display.pdev->dev;
	u8 dpcd[DP_RECEIVER_CAP_SIZE];
	int ret;

	scoped_guard(mutex, &dp->plugged_lock) {
		if (!dp->dsc_control_bound || !connector ||
		    !READ_ONCE(dp->drm_dev->registered) ||
		    dp->sst_recovery_attachment != dp->attachment ||
		    !dp->sst_link_unavailable || (dp->plugged && !dp->cached_edid) ||
		    dp->sst_recovery_attempts >= SST_RECOVERY_ATTEMPTS ||
		    dp->sink_mst_capable || dp->msm_dp_display.mst_active ||
		    (dp->link->sink_request &
		     (DP_TEST_LINK_TRAINING | DP_TEST_LINK_PHY_TEST_PATTERN)))
			return;

		dp->sst_recovery_attempts++;
		if (READ_ONCE(dp->stream_pm_active) ||
		    READ_ONCE(dp->stream_link_attempted) ||
		    READ_ONCE(dp->msm_dp_display.active_stream_cnt)) {
			msm_dp_display_queue_sst_recovery(dp);
			return;
		}

		if (!dp->plugged) {
			ret = msm_dp_hpd_plug_locked(dp);
		} else {
			ret = pm_runtime_resume_and_get(dev);
			if (ret < 0) {
				msm_dp_display_queue_sst_recovery(dp);
				return;
			}

			ret = msm_dp_display_restore_idle_aux(dp);
			if (!ret)
				ret = drm_dp_read_dpcd_caps(dp->aux, dpcd);
			if (!ret) {
				ret = msm_dp_display_check_sst_attachment(dp);
				if (ret)
					msm_dp_display_restore_idle_aux(dp);
			}
			pm_runtime_put_sync(dev);
		}

		if (ret) {
			drm_dbg_dp(dp->drm_dev, "SST recovery attempt %u failed: %d\n",
				   dp->sst_recovery_attempts, ret);
			msm_dp_display_queue_sst_recovery(dp);
			return;
		}

		WRITE_ONCE(dp->sst_link_unavailable, false);
		dp->link_failed = false;
		dp->link_status_notified = false;
	}

	/* Request a modeset even when userspace missed the short disconnect. */
	if (!READ_ONCE(dp->msm_dp_display.mst_active))
		drm_connector_set_link_status_property(connector, DRM_MODE_LINK_STATUS_BAD);
	drm_kms_helper_connector_hotplug_event(connector);
}

static int msm_dp_display_dsc_health(struct msm_dp_display_private *dp)
{
	u8 status[DP_LINK_STATUS_SIZE], value, count[2];
	int ret;

	WRITE_ONCE(dp->panel->dsc_counter_valid, false);
	ret = drm_dp_dpcd_read_link_status(dp->aux, status);
	if (ret)
		return ret;
	if (!drm_dp_channel_eq_ok(status, dp->link->link_params.num_lanes))
		return -ENOLINK;
	ret = drm_dp_dpcd_read_byte(dp->aux, DP_DSC_ENABLE, &value);
	if (ret)
		return ret;
	if (!(value & DP_DECOMPRESSION_EN))
		return -EIO;
	ret = drm_dp_dpcd_read_byte(dp->aux, DP_FEC_CONFIGURATION, &value);
	if (ret)
		return ret;
	if (!(value & DP_FEC_READY))
		return -EIO;
	if (!(dp->panel->fec_cap & DP_FEC_UNCORR_BLK_ERROR_COUNT_CAP))
		return 0;
	if ((value & (DP_FEC_ERR_COUNT_SEL_MASK | DP_FEC_LANE_SELECT_MASK)) !=
	    DP_FEC_UNCORR_BLK_ERROR_COUNT)
		return -EIO;
	ret = drm_dp_dpcd_read_data(dp->aux, DP_FEC_ERROR_COUNT_LSB, count, sizeof(count));
	if (ret)
		return ret;
	if (!(count[1] & DP_FEC_ERR_COUNT_VALID))
		return 0;
	dp->panel->dsc_uncorrected = count[0] | ((count[1] & DP_FEC_ERROR_COUNT_MASK) << 8);
	WRITE_ONCE(dp->panel->dsc_counter_valid, true);
	return dp->panel->dsc_uncorrected ? -EILSEQ : 0;
}

static void msm_dp_display_dsc_health_work(struct work_struct *work)
{
	struct msm_dp_display_private *dp = container_of(to_delayed_work(work),
		struct msm_dp_display_private, dsc_health_work);
	int ret;

	scoped_guard(mutex, &dp->plugged_lock) {
		if (!dp->dsc_control_bound || !dp->plugged || !dp->panel->dsc_active ||
		    !dp->msm_dp_display.active_stream_cnt || dp->panel->dsc_failed)
			return;
		ret = msm_dp_display_dsc_health(dp);
		if (!ret) {
			schedule_delayed_work(&dp->dsc_health_work, HZ);
			return;
		}
		dp->panel->dsc_last_error = ret;
	}
	msm_dp_display_set_link_failure(&dp->msm_dp_display, true);
}

int msm_dp_get_mst_max_stream(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	return msm_dp_ctrl_get_stream_cnt(dp->ctrl);
}

int msm_dp_mst_register(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	return msm_dp_mst_mgr_init(msm_dp_display, dp->link,
				   msm_dp_ctrl_get_stream_cnt(dp->ctrl), dp->aux);
}

void msm_dp_mst_unregister(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (!msm_dp_display->msm_dp_mst)
		return;
	synchronize_irq(dp->irq);
	cancel_delayed_work_sync(&dp->sst_recovery_work);
	cancel_delayed_work_sync(&dp->dsc_health_work);
	cancel_work_sync(&dp->link_status_work);
	msm_dp_mst_mgr_destroy(msm_dp_display);
}

static int msm_dp_display_probe(struct platform_device *pdev)
{
	int rc = 0;
	struct msm_dp_display_private *dp;
	const struct msm_dp_desc *desc;

	if (!pdev || !pdev->dev.of_node) {
		DRM_ERROR("pdev not found\n");
		return -ENODEV;
	}

	dp = devm_kzalloc(&pdev->dev, sizeof(*dp), GFP_KERNEL);
	if (!dp)
		return -ENOMEM;

	desc = msm_dp_display_get_desc(pdev);
	if (!desc)
		return -EINVAL;

	dp->msm_dp_display.pdev = pdev;
	dp->id = desc->id;
	dp->msm_dp_display.connector_type = msm_dp_display_get_connector_type(pdev, desc);
	dp->wide_bus_supported = desc->wide_bus_supported;
	dp->msm_dp_display.is_edp =
		(dp->msm_dp_display.connector_type == DRM_MODE_CONNECTOR_eDP);
	dp->hpd_isr_status = 0;

	mutex_init(&dp->plugged_lock);
	mutex_init(&dp->cec_lock);
	INIT_WORK(&dp->link_status_work, msm_dp_display_link_status_work);
	INIT_DELAYED_WORK(&dp->sst_recovery_work, msm_dp_display_sst_recovery_work);
	INIT_DELAYED_WORK(&dp->dsc_health_work, msm_dp_display_dsc_health_work);

	rc = msm_dp_display_get_io(dp);
	if (rc)
		return rc;

	rc = msm_dp_init_sub_modules(dp);
	if (rc) {
		DRM_ERROR("init sub module failed\n");
		return -EPROBE_DEFER;
	}

	/* Store DP audio handle inside DP display */
	dp->msm_dp_display.msm_dp_audio = dp->audio;

	init_completion(&dp->audio_comp);

	platform_set_drvdata(pdev, &dp->msm_dp_display);

	rc = devm_pm_runtime_enable(&pdev->dev);
	if (rc)
		goto err;

	rc = msm_dp_display_request_irq(dp);
	if (rc)
		goto err;

	if (dp->msm_dp_display.is_edp) {
		rc = devm_of_dp_aux_populate_bus(dp->aux, msm_dp_auxbus_done_probe);
		if (rc) {
			DRM_ERROR("eDP auxbus population failed, rc=%d\n", rc);
			goto err;
		}
	} else {
		rc = msm_dp_display_probe_tail(&pdev->dev);
		if (rc)
			goto err;
	}

	if (of_device_is_compatible(pdev->dev.of_node, "qcom,sm7675-dp")) {
		rc = device_add_group(&pdev->dev, &uke_dp_stream_group);
		if (rc) {
			component_del(&pdev->dev, &msm_dp_display_comp_ops);
			goto err;
		}
	}
	return rc;

err:
	disable_work_sync(&dp->link_status_work);
	disable_delayed_work_sync(&dp->sst_recovery_work);
	disable_delayed_work_sync(&dp->dsc_health_work);
	msm_dp_display_deinit_sub_modules(dp);
	return rc;
}

static void msm_dp_display_remove(struct platform_device *pdev)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(&pdev->dev);

	if (of_device_is_compatible(pdev->dev.of_node, "qcom,sm7675-dp"))
		device_remove_group(&pdev->dev, &uke_dp_stream_group);
	disable_delayed_work_sync(&dp->sst_recovery_work);
	disable_delayed_work_sync(&dp->dsc_health_work);
	disable_work_sync(&dp->link_status_work);
	component_del(&pdev->dev, &msm_dp_display_comp_ops);
	msm_dp_display_deinit_sub_modules(dp);
	platform_set_drvdata(pdev, NULL);
}

static int msm_dp_pm_runtime_suspend(struct device *dev)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);

	disable_irq(dp->irq);

	if (dp->msm_dp_display.is_edp) {
		msm_dp_display_host_phy_exit(dp);
		msm_dp_aux_hpd_disable(dp->aux);
	}
	msm_dp_display_host_deinit(dp);

	return 0;
}

static int msm_dp_pm_runtime_resume(struct device *dev)
{
	struct msm_dp_display_private *dp = dev_get_dp_display_private(dev);
	int ret;

	/*
	 * for eDP, host cotroller, HPD block and PHY are enabled here
	 * but with HPD irq disabled
	 *
	 * for DP, only host controller is enabled here.
	 * HPD block is enabled at msm_dp_bridge_hpd_enable()
	 * PHY will be enabled at plugin handler later
	 */
	ret = msm_dp_display_host_init(dp);
	if (ret)
		return ret;

	if (dp->msm_dp_display.is_edp) {
		msm_dp_aux_hpd_enable(dp->aux);
		ret = msm_dp_display_host_phy_init(dp);
		if (ret < 0) {
			msm_dp_aux_hpd_disable(dp->aux);
			msm_dp_display_host_deinit(dp);
			return ret;
		}
	}

	enable_irq(dp->irq);
	return 0;
}

static const struct dev_pm_ops msm_dp_pm_ops = {
	SET_RUNTIME_PM_OPS(msm_dp_pm_runtime_suspend, msm_dp_pm_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend,
				pm_runtime_force_resume)
};

static struct platform_driver msm_dp_display_driver = {
	.probe  = msm_dp_display_probe,
	.remove = msm_dp_display_remove,
	.driver = {
		.name = "msm-dp-display",
		.of_match_table = msm_dp_dt_match,
		.suppress_bind_attrs = true,
		.pm = &msm_dp_pm_ops,
	},
};

int __init msm_dp_register(void)
{
	int ret;

	ret = platform_driver_register(&msm_dp_display_driver);
	if (ret)
		DRM_ERROR("Dp display driver register failed");

	return ret;
}

void __exit msm_dp_unregister(void)
{
	platform_driver_unregister(&msm_dp_display_driver);
}

bool msm_dp_needs_periph_flush(const struct msm_dp *msm_dp_display,
			       const struct drm_display_mode *mode)
{
	const struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	return dp->color_needs_flush ||
		drm_mode_is_420_only(&msm_dp_display->connector->display_info, mode);
}

/* The CTA Colorimetry Data Block advertises non-constant-luminance
 * BT.2020 YCC separately from BT.2020 RGB and constant-luminance YCC.
 * drm_edid_raw() bounds the extension count against the cached allocation.
 */
static bool msm_dp_has_bt2020_ycc(const struct edid *edid)
{
	unsigned int i;

	if (!edid)
		return false;
	for (i = 1; i <= edid->extensions; i++) {
		const u8 *cta = (const u8 *)edid + i * EDID_LENGTH;
		unsigned int pos, end = cta[2];

		if (cta[0] != CEA_EXT || cta[1] < 3 || end < 4 || end > 127)
			continue;
		for (pos = 4; pos < end; ) {
			unsigned int header = cta[pos++];
			unsigned int len = header & 31;

			if (len > end - pos)
				break;
			if ((header >> 5) == 7 && len >= 3 && cta[pos] == 5 &&
			    (cta[pos + 1] & BIT(6)))
				return true;
			pos += len;
		}
	}
	return false;
}

/* A leased DSI connector still owns the pair. Observe the requested route
 * under the connector lock, including a detach in the same commit.
 */
static bool msm_dp_panel_uses_pair(struct drm_atomic_commit *state)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *conn;
	bool needed = false;

	drm_modeset_lock_assert_held(&state->dev->mode_config.connection_mutex);
	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(conn, &iter) {
		struct drm_connector_state *cs;
		struct drm_crtc_state *crtc;

		if (conn->connector_type != DRM_MODE_CONNECTOR_DSI)
			continue;
		cs = drm_atomic_get_new_connector_state(state, conn) ?: conn->state;
		/* O82 is fixed. A missing CRTC is also the handoff between
		 * KWin and a DRM lessee, or a temporary DPMS blank. Neither
		 * may strand the panel by taking its only DSC pair. Only an
		 * explicit uncompressed DSI mode can release it here.
		 */
		crtc = cs && cs->crtc ? drm_atomic_get_new_crtc_state(state, cs->crtc) : NULL;
		if (!crtc || !qcom_uke_o82_raw_link_mode(&crtc->adjusted_mode)) {
			needed = true;
			break;
		}
	}
	drm_connector_list_iter_end(&iter);
	return needed;
}

static bool msm_dp_hdr_422_fits(const struct msm_dp_display_private *dp,
				const struct drm_connector_state *conn_state,
				const struct drm_display_mode *mode)
{
	const struct drm_display_info *info = &conn_state->connector->display_info;
	const struct msm_dp_link_info *link = &dp->link->link_caps;

	/* Keep the native SST, CDM, VSC, sink and forced DSC restrictions.
	 * A 10-bit 4:2:2 pixel takes 20 bits of link payload, not 30.
	 */
	return mode->hdisplay > 2560 && mode->hdisplay <= 3840 &&
	       conn_state->colorspace == DRM_MODE_COLORIMETRY_BT2020_RGB &&
	       conn_state->max_requested_bpc >= 10 && info->bpc >= 10 &&
	       of_machine_is_compatible("xiaomi,uke") &&
	       msm_dp_sdr_422_fallback(dp, info, mode) &&
	       msm_dp_utils_link_fits(mode->clock, 20, link->rate, link->num_lanes, false) &&
	       msm_dp_utils_tmds_fits(mode->clock, 30,
				      info->is_hdmi ? info->max_tmds_clock : 0, false) &&
	       msm_dp_has_bt2020_ycc(drm_edid_raw(dp->cached_edid)) &&
	       msm_dp_panel_uses_pair(conn_state->state);
}

int msm_dp_display_atomic_check(struct msm_dp *display,
			       const struct drm_display_mode *mode,
			       struct drm_connector_state *conn_state,
			       struct msm_dp_bridge_state *state)
{
	struct msm_dp_display_private *dp =
		container_of(display, struct msm_dp_display_private, msm_dp_display);
	const struct drm_display_info *info = &conn_state->connector->display_info;
	enum dp_pixelformat pixel_format = drm_mode_is_420_only(info, mode) ?
		DP_PIXELFORMAT_YUV420 : DP_PIXELFORMAT_RGB;
	int bpp, ret;
	unsigned int bpc;
	bool hdr, uncompressed_sdr;

	guard(mutex)(&dp->plugged_lock);
	if (!dp->plugged || dp->sst_link_unavailable ||
	    !dp->link->link_caps.rate || !dp->link->link_caps.num_lanes)
		return -ENODEV;
	ret = msm_dp_utils_pack_hdr_sdp(conn_state, &state->hdr_sdp);
	if (ret)
		return ret;
	state->hdr_enabled = !!conn_state->hdr_output_metadata;
	if (state->hdr_enabled && dp->panel->hw_revision < DP_HW_VERSION_1_0)
		return -EINVAL;
	memset(&state->dsc, 0, sizeof(state->dsc));
	state->uncompressed_bpp = 0;
	hdr = state->hdr_enabled && state->hdr_sdp.db[2] != HDMI_EOTF_TRADITIONAL_GAMMA_SDR;
	bpp = msm_dp_utils_select_bpp(info->bpc, conn_state->max_requested_bpc ?: 8,
		mode->clock, dp->link->link_caps.rate, dp->link->link_caps.num_lanes,
		pixel_format == DP_PIXELFORMAT_YUV420, hdr,
		info->is_hdmi ? info->max_tmds_clock : 0);
	/* Choose the packing before the bridge compares old and new streams.
	 * Cliffs has only one paired DSC route, needed by the bonded panel.
	 */
	if (hdr && bpp == -ENOSPC && pixel_format == DP_PIXELFORMAT_RGB &&
	    msm_dp_hdr_422_fits(dp, conn_state, mode)) {
		pixel_format = DP_PIXELFORMAT_YUV422;
		bpp = 30;
	}

	/* Keep eight-bit samples when chroma subsampling fits the link. */
	if ((bpp == -ENOSPC || bpp == 18) && pixel_format == DP_PIXELFORMAT_RGB &&
	    !state->hdr_enabled &&
	    conn_state->colorspace == DRM_MODE_COLORIMETRY_DEFAULT &&
	    (info->bpc ?: 8) >= 8 && (conn_state->max_requested_bpc ?: 8) >= 8) {
		if (msm_dp_sdr_420_fallback(dp, info, mode))
			pixel_format = DP_PIXELFORMAT_YUV420;
		else if (msm_dp_sdr_422_fallback(dp, info, mode))
			pixel_format = DP_PIXELFORMAT_YUV422;
		if (pixel_format != DP_PIXELFORMAT_RGB)
			bpp = 24;
	}

	bpc = round_down(min3(info->bpc ?: 8U, conn_state->max_requested_bpc ?: 8U, 10U), 2);
	while (bpc >= (hdr ? 10 : 8) && info->is_hdmi &&
	       !msm_dp_utils_tmds_fits(mode->clock, bpc * 3, info->max_tmds_clock, false))
		bpc -= 2;

	/* Keep a validated SDR alternative for the shared DSC engines on Uke. */
	uncompressed_sdr = bpp >= 18 && !state->hdr_enabled &&
		conn_state->colorspace == DRM_MODE_COLORIMETRY_DEFAULT &&
		!display->is_edp && !display->mst_active &&
		of_machine_is_compatible("xiaomi,uke");

	if (dp->panel->dsc_requested && dp->panel->dsc_force &&
	    (pixel_format != DP_PIXELFORMAT_RGB || !dp->wide_bus_supported))
		return -EOPNOTSUPP;
	if (dp->panel->dsc_requested && !dp->panel->dsc_failed &&
	    pixel_format == DP_PIXELFORMAT_RGB && dp->wide_bus_supported &&
	    (dp->panel->dsc_force ||
	     (!(uncompressed_sdr && bpp >= 24) && bpp < (int)bpc * 3))) {
		ret = -ENOSPC;
		for (; bpc >= (hdr ? 10 : 8); bpc -= 2) {
			if (info->is_hdmi && !msm_dp_utils_tmds_fits(mode->clock, bpc * 3,
								   info->max_tmds_clock, false))
				continue;
			ret = msm_dp_dsc_prepare_sst(dp->panel->dsc_dpcd, dp->panel->fec_cap,
				mode, bpc, dp->link->link_caps.rate, dp->link->link_caps.num_lanes,
				&state->dsc);
			if (!ret)
				break;
		}
		if (ret && dp->panel->dsc_force)
			return ret;
		if (!ret) {
			if (!dp->panel->dsc_force && uncompressed_sdr)
				state->uncompressed_bpp = bpp;
			bpp = bpc * 3;
		}
	}
	if (bpp < 0)
		return bpp;
	state->bpp = bpp;
	state->pixel_format = pixel_format;
	state->colorspace = hdr && pixel_format == DP_PIXELFORMAT_YUV422 ?
			    DRM_MODE_COLORIMETRY_BT2020_YCC : conn_state->colorspace;
	state->vsc_enabled = pixel_format != DP_PIXELFORMAT_RGB || state->hdr_enabled ||
		state->colorspace != DRM_MODE_COLORIMETRY_DEFAULT;
	if (!state->vsc_enabled)
		return 0;
	if (!dp->link->vsc_sdp_supported)
		return -EINVAL;
	return msm_dp_utils_pack_vsc_sdp(&state->vsc_sdp, state->colorspace, bpp / 3,
				      pixel_format);
}

u32 msm_dp_stream_chroma_format(const struct msm_dp *display,
				struct drm_atomic_commit *state)
{
	const struct msm_dp_display_private *dp;
	struct drm_bridge_state *bridge_state;
	enum dp_pixelformat pixel_format;
	u32 bpp;

	if (!display || display->is_edp || display->mst_active ||
	    !display->bridge ||
	    !display->bridge->ycbcr_420_allowed ||
	    !of_device_is_compatible(display->pdev->dev.of_node, "qcom,sm7675-dp"))
		return 0;

	if (state) {
		bridge_state = drm_atomic_get_new_bridge_state(state, display->bridge);
		if (!bridge_state)
			return 0;
		pixel_format = to_dp_bridge_state(bridge_state)->pixel_format;
		bpp = to_dp_bridge_state(bridge_state)->bpp;
	} else {
		dp = container_of(display, struct msm_dp_display_private, msm_dp_display);
		pixel_format = dp->panel->msm_dp_mode.pixel_format;
		bpp = dp->panel->msm_dp_mode.bpp;
	}

	switch (pixel_format) {
	case DP_PIXELFORMAT_YUV420:
		return DRM_FORMAT_YUV420;
	case DP_PIXELFORMAT_YUV422:
		return bpp == 30 ? DRM_FORMAT_Y210 : DRM_FORMAT_YUYV;
	default:
		return 0;
	}
}

bool msm_dp_crtc_try_uncompressed(struct drm_crtc_state *crtc_state)
{
	struct msm_drm_private *priv = crtc_state->crtc->dev->dev_private;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(priv->kms->dp); i++) {
		struct msm_dp *display = priv->kms->dp[i];
		struct drm_bridge_state *bridge_state;
		struct msm_dp_bridge_state *state;
		struct drm_bridge *bridge;

		if (!display || !display->bridge)
			continue;
		bridge = display->bridge;
		if (!bridge->encoder ||
		    !(crtc_state->encoder_mask & drm_encoder_mask(bridge->encoder)))
			continue;

		bridge_state = drm_atomic_get_new_bridge_state(crtc_state->state, bridge);
		if (!bridge_state)
			continue;
		state = to_dp_bridge_state(bridge_state);
		if (!state->uncompressed_bpp || !state->dsc.dsc.bits_per_pixel)
			continue;

		memset(&state->dsc, 0, sizeof(state->dsc));
		state->bpp = state->uncompressed_bpp;
		state->uncompressed_bpp = 0;
		return true;
	}
	return false;
}

struct drm_dsc_config *msm_dp_get_dsc_config(struct msm_dp *display,
					  struct drm_atomic_commit *state)
{
	struct msm_dp_display_private *dp =
		container_of(display, struct msm_dp_display_private, msm_dp_display);
	struct msm_dp_dsc_config *config = &dp->panel->dsc;
	struct drm_bridge_state *bridge_state;

	if (display->is_edp || display->mst_active ||
	    !of_device_is_compatible(display->pdev->dev.of_node, "qcom,sm7675-dp"))
		return NULL;
	if (state) {
		bridge_state = drm_atomic_get_new_bridge_state(state, display->bridge);
		if (bridge_state)
			config = &to_dp_bridge_state(bridge_state)->dsc;
	}
	return config->dsc.bits_per_pixel ? &config->dsc : NULL;
}

bool msm_dp_wide_bus_available(const struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (dp->panel->msm_dp_mode.pixel_format == DP_PIXELFORMAT_YUV420)
		return false;

	return dp->wide_bus_supported;
}

void msm_dp_display_debugfs_init(struct msm_dp *msm_dp_display, struct dentry *root, bool is_edp)
{
	struct msm_dp_display_private *dp;
	struct device *dev;
	int rc;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);
	dev = &dp->msm_dp_display.pdev->dev;

	rc = msm_dp_debug_init(dev, dp->panel, dp->link, msm_dp_display, root, is_edp);
	if (rc)
		DRM_ERROR("failed to initialize debug, rc = %d\n", rc);
}

int msm_dp_modeset_init(struct msm_dp *msm_dp_display, struct drm_device *dev,
			struct drm_encoder *encoder, bool yuv_supported)
{
	struct msm_dp_display_private *msm_dp_priv;
	int ret;

	msm_dp_display->drm_dev = dev;

	msm_dp_priv = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	ret = msm_dp_bridge_init(msm_dp_display, dev, encoder, yuv_supported);
	if (ret) {
		DRM_DEV_ERROR(dev->dev,
			"failed to create dp bridge: %d\n", ret);
		return ret;
	}

	/* Give the physical external connector its existing AUX DDC bus. */
	if (!msm_dp_display->is_edp)
		msm_dp_display->bridge->ddc = &msm_dp_priv->aux->ddc;

	msm_dp_display->connector = msm_dp_drm_connector_init(msm_dp_display, encoder);
	if (IS_ERR(msm_dp_display->connector)) {
		ret = PTR_ERR(msm_dp_display->connector);
		DRM_DEV_ERROR(dev->dev,
			"failed to create dp connector: %d\n", ret);
		msm_dp_display->connector = NULL;
		return ret;
	}

	msm_dp_priv->panel->connector = msm_dp_display->connector;
	if (IS_ENABLED(CONFIG_DRM_DISPLAY_DP_AUX_CEC) && !msm_dp_display->is_edp &&
	    of_device_is_compatible(msm_dp_display->pdev->dev.of_node, "qcom,sm7675-dp")) {
		guard(mutex)(&msm_dp_priv->cec_lock);
		drm_dp_cec_register_connector(msm_dp_priv->aux, msm_dp_display->connector);
		msm_dp_priv->cec_registered = true;
	}

	return 0;
}

int msm_dp_display_set_mode_helper(struct msm_dp *msm_dp_display,
				   struct drm_atomic_commit *state,
				   struct drm_encoder *encoder,
				   struct msm_dp_panel *msm_dp_panel)
{
	struct drm_crtc *crtc;
	struct drm_crtc_state *crtc_state;
	const struct msm_dp_bridge_state *color = NULL;

	crtc = drm_atomic_get_new_crtc_for_encoder(state, encoder);
	if (!crtc)
		return 0;
	crtc_state = drm_atomic_get_new_crtc_state(state, crtc);
	if (!msm_dp_display->mst_active &&
	    of_device_is_compatible(msm_dp_display->pdev->dev.of_node, "qcom,sm7675-dp"))
		color = to_dp_bridge_state(drm_atomic_get_new_bridge_state(state,
								    msm_dp_display->bridge));

	/*
	 * The DPU encoder's .atomic_enable() reads the mode's YUV420 / wide bus
	 * state and runs before the bridge's .atomic_enable(), so the mode must
	 * be programmed here, in .atomic_pre_enable().
	 */
	return msm_dp_display_set_mode(msm_dp_display, &crtc_state->adjusted_mode, msm_dp_panel, color);
}

void msm_dp_display_atomic_pre_enable(struct msm_dp *msm_dp_display,
				      struct drm_atomic_commit *state)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	msm_dp_display_set_mode_helper(msm_dp_display, state,
				      msm_dp_display->bridge->encoder, dp->panel);
}

void msm_dp_display_atomic_enable(struct msm_dp *msm_dp_display,
				  struct drm_atomic_commit *state)
{
	int rc = 0;
	struct msm_dp_display_private *dp;
	const struct msm_dp_bridge_state *color = NULL;
	u32 attachment;
	bool link_failed = false;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);
	attachment = READ_ONCE(dp->attachment);
	if (of_device_is_compatible(msm_dp_display->pdev->dev.of_node, "qcom,sm7675-dp"))
		color = to_dp_bridge_state(drm_atomic_get_new_bridge_state(state,
								    msm_dp_display->bridge));

	rc = msm_dp_display_prepare_link(msm_dp_display, 0);
	if (rc) {
		link_failed = true;
		DRM_ERROR("DP display prepare failed, rc=%d\n", rc);
		goto failed;
	}

	rc = msm_dp_display_enable(dp, dp->panel, color, 0);
	if (rc) {
		DRM_ERROR("DP display enable failed, rc=%d\n", rc);
		goto failed;
	}

	rc = msm_dp_display_post_enable(msm_dp_display);
	if (rc) {
		DRM_ERROR("DP display post enable failed, rc=%d\n", rc);
		msm_dp_display_disable(dp, dp->panel);
		goto failed;
	}

	drm_dbg_dp(msm_dp_display->drm_dev, "type=%d Done\n", msm_dp_display->connector_type);
	msm_dp_display_set_link_failure(msm_dp_display, false);
	if (READ_ONCE(dp->panel->dsc_active))
		schedule_delayed_work(&dp->dsc_health_work, HZ);
	return;

failed:
	msm_dp_ctrl_off_pixel_clk(dp->ctrl, dp->panel);
	WRITE_ONCE(dp->panel->dsc_last_error, rc);
	WRITE_ONCE(dp->panel->hdr_active, false);
	msm_dp_display_unprepare(msm_dp_display);
	msm_dp_display_finish_failed_sst(dp, attachment, rc, link_failed);
}

int msm_dp_display_enable_helper(struct msm_dp *msm_dp_display,
				  struct msm_dp_panel *msm_dp_panel, u8 fec)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);
	int ret;

	if (!msm_dp_display->link_ready)
		return -EIO;
	ret = msm_dp_display_enable(dp, msm_dp_panel, NULL, fec);
	if (ret) {
		drm_err(dp->drm_dev, "MST stream enable failed: %d\n", ret);
		return ret;
	}
	if (msm_dp_panel->stream_id == DP_STREAM_0) {
		ret = msm_dp_display_post_enable(msm_dp_display);
		if (ret)
			msm_dp_display_disable(dp, msm_dp_panel);
	}
	return ret;
}

int msm_dp_display_mst_send_act(struct msm_dp *msm_dp_display, struct msm_dp_panel *panel)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (!msm_dp_display->active_stream_cnt)
		return 0;
	msm_dp_ctrl_mst_timeslot_setup(dp->ctrl);
	return msm_dp_ctrl_mst_send_act(dp->ctrl, panel);
}

void msm_dp_display_disable_helper(struct msm_dp *msm_dp_display,
				   struct msm_dp_panel *msm_dp_panel)
{
	struct msm_dp_display_private *dp =
		container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	/*
	 * If .atomic_enable() bailed out - link training failure is the common
	 * case - the mainlink was never brought up and ->active_stream_cnt stayed false.
	 * Driving the PUSH_IDLE pattern into a controller that was never
	 * enabled times out, and .atomic_post_disable() then drops the
	 * controller's runtime-PM reference without tearing the PHY back down,
	 * because msm_dp_display_disable() returns early on !active_stream_cnt.  On
	 * glymur (Snapdragon X2 Elite) that combination is answered by a
	 * TrustZone-level SOCCP/ADSP force-stop and a silent SoC reset.
	 * There is nothing to push idle, so leave it alone.
	 */
	if (!msm_dp_panel->stream_active)
		return;

	/*
	 * An unavailable Cliffs SST link cannot acknowledge PUSH_IDLE.
	 * Continue ordinary stream retirement and AUX recovery instead.
	 */
	if (msm_dp_panel == dp->panel && msm_dp_display_uses_idle_aux(dp) &&
	    !READ_ONCE(msm_dp_display->mst_active) &&
	    (!READ_ONCE(dp->plugged) || READ_ONCE(dp->sst_link_unavailable)))
		return;

	msm_dp_ctrl_push_vcpf(dp->ctrl, msm_dp_panel);
	if (msm_dp_display_mst_send_act(msm_dp_display, msm_dp_panel))
		drm_err(dp->drm_dev, "MST payload ACT failed during disable\n");
}

void msm_dp_display_atomic_disable(struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display;

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);

	msm_dp_display_disable_helper(dp, msm_dp_display->panel);
}

void msm_dp_display_unprepare(struct msm_dp *msm_dp_display)
{
	struct msm_dp_display_private *dp;
	bool idle_aux, keep_aux;
	int ret;

	dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	if (msm_dp_display->active_stream_cnt) {
		drm_dbg_dp(dp->drm_dev, "stream still active, return\n");
		return;
	}
	if (!dp->stream_pm_active)
		return;

	scoped_guard(mutex, &dp->plugged_lock) {
		/* HPD may read DPCD while a connected display has no video stream. */
		idle_aux = msm_dp_display_uses_idle_aux(dp);
		keep_aux = dp->plugged && idle_aux;
		if (!dp->plugged)
			msm_dp_display_set_detached(dp, true);

		if (dp->stream_link_attempted) {
			/* HPD low has already disabled SM7675 AUX transfers. */
			if (!dp->link->sink_count && (!idle_aux || keep_aux))
				msm_dp_link_psm_config(dp->link, &dp->link->link_caps, true);
			ret = msm_dp_ctrl_off_link(dp->ctrl, dp->panel, keep_aux);
			dp->stream_link_attempted = false;
			if (keep_aux) {
				if (!ret)
					ret = msm_dp_display_restore_idle_aux(dp);
				if (ret)
					drm_err(dp->drm_dev, "Failed to restore idle DP AUX: %d\n", ret);
			} else if (!ret && !dp->link->sink_count && !idle_aux) {
				/* Detached SM7675 releases the PHY below without restarting it. */
				ret = msm_dp_ctrl_reinit_phy(dp->ctrl, false);
				if (ret)
					drm_err(dp->drm_dev, "DP PHY restart failed: %d\n", ret);
			}
		}
		if (!keep_aux)
			msm_dp_display_host_phy_exit(dp);

		WRITE_ONCE(dp->stream_pm_active, false);
		msm_dp_display->link_ready = false;
	}
	pm_runtime_put_sync(&msm_dp_display->pdev->dev);
}

void msm_dp_display_atomic_post_disable_helper(struct msm_dp *dp, struct msm_dp_panel *msm_dp_panel)
{
	struct msm_dp_display_private *msm_dp_display;

	msm_dp_display = container_of(dp, struct msm_dp_display_private, msm_dp_display);
	if (!msm_dp_panel->stream_active)
		return;

	if (dp->is_edp)
		msm_dp_hpd_unplug_handle(msm_dp_display);

	if (msm_dp_panel->stream_id == DP_STREAM_0)
		msm_dp_display_audio_notify_disable(msm_dp_display);

	msm_dp_display_disable(msm_dp_display, msm_dp_panel);
	WRITE_ONCE(msm_dp_panel->hdr_active, false);
}

void msm_dp_display_atomic_post_disable(struct msm_dp *dp)
{
	struct msm_dp_display_private *msm_dp_display =
		container_of(dp, struct msm_dp_display_private, msm_dp_display);

	cancel_delayed_work_sync(&msm_dp_display->dsc_health_work);
	msm_dp_display_atomic_post_disable_helper(dp, msm_dp_display->panel);
	msm_dp_display_unprepare(dp);
}

void msm_dp_bridge_hpd_enable(struct drm_bridge *bridge)
{
	struct msm_dp_bridge *msm_dp_bridge = to_dp_bridge(bridge);
	struct msm_dp *msm_dp_display = msm_dp_bridge->msm_dp_display;
	struct msm_dp_display_private *dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	/*
	 * this is for external DP with hpd irq enabled case,
	 * step-1: msm_dp_pm_runtime_resume() enable dp host only
	 * step-2: enable hdp block and have hpd irq enabled here
	 * step-3: waiting for plugin irq while phy is not initialized
	 * step-4: DP PHY is initialized at plugin handler before link training
	 *
	 */
	if (pm_runtime_resume_and_get(&msm_dp_display->pdev->dev)) {
		DRM_ERROR("failed to resume power\n");
		return;
	}

	msm_dp_aux_hpd_enable(dp->aux);
	msm_dp_aux_hpd_intr_enable(dp->aux);
	dp->hpd_pm_active = true;
}

void msm_dp_bridge_hpd_disable(struct drm_bridge *bridge)
{
	struct msm_dp_bridge *msm_dp_bridge = to_dp_bridge(bridge);
	struct msm_dp *msm_dp_display = msm_dp_bridge->msm_dp_display;
	struct msm_dp_display_private *dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);

	/* HPD enable cannot report a runtime resume failure to DRM. */
	if (!dp->hpd_pm_active)
		return;

	dp->hpd_pm_active = false;
	msm_dp_aux_hpd_intr_disable(dp->aux);
	msm_dp_aux_hpd_disable(dp->aux);

	pm_runtime_put_sync(&msm_dp_display->pdev->dev);
}

void msm_dp_bridge_hpd_notify(struct drm_bridge *bridge,
			      struct drm_connector *connector,
			      enum drm_connector_status status,
			      enum drm_connector_dp_event event)
{
	struct msm_dp_bridge *msm_dp_bridge = to_dp_bridge(bridge);
	struct msm_dp *msm_dp_display = msm_dp_bridge->msm_dp_display;
	struct msm_dp_display_private *dp = container_of(msm_dp_display, struct msm_dp_display_private, msm_dp_display);
	u32 hpd_link_status;

	if (pm_runtime_resume_and_get(&msm_dp_display->pdev->dev)) {
		DRM_ERROR("failed to pm_runtime_resume\n");
		return;
	}

	hpd_link_status = msm_dp_aux_is_link_connected(dp->aux);

	drm_dbg_dp(dp->drm_dev, "type=%d link hpd_link_status=0x%x, status=%d\n",
		   msm_dp_display->connector_type, hpd_link_status, status);

	if (status == connector_status_connected) {
		if (hpd_link_status == ISR_HPD_REPLUG_COUNT)
			msm_dp_hpd_unplug_handle(dp);

		if (!msm_dp_hpd_plug_handle(dp) &&
		    (hpd_link_status == ISR_IRQ_HPD_PULSE_COUNT ||
		     event == DRM_CONNECTOR_DP_IRQ_HPD))
			msm_dp_irq_hpd_handle(dp);
	} else if (status == connector_status_disconnected) {
		msm_dp_hpd_unplug_handle(dp);
	}

	pm_runtime_put_sync(&msm_dp_display->pdev->dev);
}
