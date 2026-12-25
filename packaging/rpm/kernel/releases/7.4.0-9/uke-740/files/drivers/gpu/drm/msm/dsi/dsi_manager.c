// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2015, The Linux Foundation. All rights reserved.
 */

#include "drm/drm_bridge_connector.h"
#include <drm/drm_panel.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_state_helper.h>
#include <drm/uke-o82-mode.h>
#include <drm/uke-o82-fit.h>
#include <linux/hdmi.h>
#include <linux/of_graph.h>
#include <linux/debugfs.h>
#include <linux/moduleparam.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/qcom-uke-display.h>

#include "msm_kms.h"
#include "dsi.h"
#include "uke_panel.h"

#define DSI_CLOCK_MASTER	DSI_0
#define DSI_CLOCK_SLAVE		DSI_1

#define DSI_LEFT		DSI_0
#define DSI_RIGHT		DSI_1

/* According to the current drm framework sequence, take the encoder of
 * DSI_1 as master encoder
 */
#define DSI_ENCODER_MASTER	DSI_1
#define DSI_ENCODER_SLAVE	DSI_0

struct msm_dsi_manager {
	struct msm_dsi *dsi[DSI_MAX];

	bool is_bonded_dsi;
	bool is_sync_needed;
	int master_dsi_link_id;
	bool uke_dfps_failed;
	struct drm_panel *uke_dfps_panel;
	const struct qcom_uke_o82_dfps_ops *uke_dfps_ops;
	struct drm_panel *uke_abm_panel;
	int (*uke_abm_apply)(struct drm_panel *panel, unsigned int level);
};

static struct msm_dsi_manager msm_dsim_glb;
static DEFINE_MUTEX(uke_dfps_panel_lock);

#define IS_BONDED_DSI()		(msm_dsim_glb.is_bonded_dsi)
#define IS_SYNC_NEEDED()	(msm_dsim_glb.is_sync_needed)
#define IS_MASTER_DSI_LINK(id)	(msm_dsim_glb.master_dsi_link_id == id)

static inline struct msm_dsi *dsi_mgr_get_dsi(int id)
{
	return msm_dsim_glb.dsi[id];
}

static inline struct msm_dsi *dsi_mgr_get_other_dsi(int id)
{
	return msm_dsim_glb.dsi[(id + 1) % DSI_MAX];
}

static int dsi_mgr_parse_of(struct device_node *np, int id)
{
	struct msm_dsi_manager *msm_dsim = &msm_dsim_glb;

	/* We assume 2 dsi nodes have the same information of bonded dsi and
	 * sync-mode, and only one node specifies master in case of bonded mode.
	 */
	if (!msm_dsim->is_bonded_dsi)
		msm_dsim->is_bonded_dsi = of_property_read_bool(np, "qcom,dual-dsi-mode");

	if (msm_dsim->is_bonded_dsi) {
		if (of_property_read_bool(np, "qcom,master-dsi"))
			msm_dsim->master_dsi_link_id = id;
		if (!msm_dsim->is_sync_needed)
			msm_dsim->is_sync_needed = of_property_read_bool(
					np, "qcom,sync-dual-dsi");
	}

	return 0;
}

static int dsi_mgr_setup_components(int id)
{
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *other_dsi = dsi_mgr_get_other_dsi(id);
	struct msm_dsi *clk_master_dsi = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *clk_slave_dsi = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);
	int ret;

	if (!IS_BONDED_DSI()) {
		/*
		 * Set the usecase before calling msm_dsi_host_register(), which would
		 * already program the PLL source mux based on a default usecase.
		 */
		msm_dsi_phy_set_usecase(msm_dsi->phy, MSM_DSI_PHY_STANDALONE);
		msm_dsi_host_set_phy_mode(msm_dsi->host, msm_dsi->phy);

		ret = msm_dsi_host_register(msm_dsi->host);
		if (ret)
			return ret;
	} else if (other_dsi) {
		struct msm_dsi *master_link_dsi = IS_MASTER_DSI_LINK(id) ?
							msm_dsi : other_dsi;
		struct msm_dsi *slave_link_dsi = IS_MASTER_DSI_LINK(id) ?
							other_dsi : msm_dsi;

		/*
		 * PLL0 is to drive both DSI link clocks in bonded DSI mode.
		 *
		 * Set the usecase before calling msm_dsi_host_register(), which would
		 * already program the PLL source mux based on a default usecase.
		 */
		msm_dsi_phy_set_usecase(clk_master_dsi->phy,
					MSM_DSI_PHY_MASTER);
		msm_dsi_phy_set_usecase(clk_slave_dsi->phy,
					MSM_DSI_PHY_SLAVE);
		msm_dsi_host_set_phy_mode(msm_dsi->host, msm_dsi->phy);
		msm_dsi_host_set_phy_mode(other_dsi->host, other_dsi->phy);

		/* Register slave host first, so that slave DSI device
		 * has a chance to probe, and do not block the master
		 * DSI device's probe.
		 * Also, do not check defer for the slave host,
		 * because only master DSI device adds the panel to global
		 * panel list. The panel's device is the master DSI device.
		 */
		ret = msm_dsi_host_register(slave_link_dsi->host);
		if (ret)
			return ret;
		ret = msm_dsi_host_register(master_link_dsi->host);
		if (ret)
			return ret;
	}

	return 0;
}

static int enable_phy(struct msm_dsi *msm_dsi,
		      struct msm_dsi_phy_shared_timings *shared_timings)
{
	struct msm_dsi_phy_clk_request clk_req;
	bool is_bonded_dsi = IS_BONDED_DSI();

	msm_dsi_host_get_phy_clk_req(msm_dsi->host, &clk_req, is_bonded_dsi);

	return msm_dsi_phy_enable(msm_dsi->phy, &clk_req, shared_timings);
}

static int
dsi_mgr_phy_enable(int id,
		   struct msm_dsi_phy_shared_timings shared_timings[DSI_MAX])
{
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *mdsi = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *sdsi = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);
	int ret;

	/* In case of bonded DSI, some registers in PHY1 have been programmed
	 * during PLL0 clock's set_rate. The PHY1 reset called by host1 here
	 * will silently reset those PHY1 registers. Therefore we need to reset
	 * and enable both PHYs before any PLL clock operation.
	 */
	if (IS_BONDED_DSI() && mdsi && sdsi) {
		if (!mdsi->phy_enabled && !sdsi->phy_enabled) {
			msm_dsi_host_reset_phy(mdsi->host);
			msm_dsi_host_reset_phy(sdsi->host);

			ret = enable_phy(mdsi,
					 &shared_timings[DSI_CLOCK_MASTER]);
			if (ret)
				return ret;
			ret = enable_phy(sdsi,
					 &shared_timings[DSI_CLOCK_SLAVE]);
			if (ret) {
				msm_dsi_phy_disable(mdsi->phy);
				return ret;
			}
		}
	} else {
		msm_dsi_host_reset_phy(msm_dsi->host);
		ret = enable_phy(msm_dsi, &shared_timings[id]);
		if (ret)
			return ret;
	}

	msm_dsi->phy_enabled = true;

	return 0;
}

static void dsi_mgr_phy_disable(int id)
{
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *mdsi = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *sdsi = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);

	/* disable DSI phy
	 * In bonded dsi configuration, the phy should be disabled for the
	 * first controller only when the second controller is disabled.
	 */
	msm_dsi->phy_enabled = false;
	if (IS_BONDED_DSI() && mdsi && sdsi) {
		if (!mdsi->phy_enabled && !sdsi->phy_enabled) {
			msm_dsi_phy_disable(sdsi->phy);
			msm_dsi_phy_disable(mdsi->phy);
		}
	} else {
		msm_dsi_phy_disable(msm_dsi->phy);
	}
}

struct dsi_bridge {
	struct drm_bridge base;
	int id;
	struct drm_panel *o82_panel;
	bool powered;
	bool video_enabled;
	bool o82_mode_set_failed;
};

#define to_dsi_bridge(x) container_of(x, struct dsi_bridge, base)

static bool o82_rgb888_trial;
module_param(o82_rgb888_trial, bool, 0600);
MODULE_PARM_DESC(o82_rgb888_trial,
		 "Use RGB888 for fitted O82-42 modes at 30, 48 or 50 Hz, or 2000x1335 at 60 Hz");

static bool o82_rgb101010_trial;
module_param(o82_rgb101010_trial, bool, 0600);
MODULE_PARM_DESC(o82_rgb101010_trial,
		 "Use uncompressed RGB101010 when manually selecting O82-42 at 30 Hz");

static bool o82_dsc_cadence_trial;
module_param(o82_dsc_cadence_trial, bool, 0600);
MODULE_PARM_DESC(o82_dsc_cadence_trial,
		 "Match raw-trial line timing when selecting fitted O82-42 DSC at 30 or 60 Hz");

struct dsi_bridge_state {
	struct drm_bridge_state base;
	enum msm_dsi_video_transport transport;
};

#define to_dsi_bridge_state(x) container_of(x, struct dsi_bridge_state, base)

static struct drm_bridge_state *dsi_mgr_bridge_create_state(struct drm_bridge *bridge)
{
	struct dsi_bridge_state *state;

	state = kzalloc_obj(*state);
	if (!state)
		return ERR_PTR(-ENOMEM);
	__drm_atomic_helper_bridge_state_init(&state->base, bridge);
	state->transport = MSM_DSI_VIDEO_PANEL_DEFAULT;
	return &state->base;
}

static struct drm_bridge_state *dsi_mgr_bridge_duplicate_state(struct drm_bridge *bridge)
{
	const struct drm_bridge_state *current_state = drm_bridge_get_current_state(bridge);
	struct dsi_bridge_state *state;

	if (WARN_ON(!current_state))
		return NULL;
	state = kzalloc_obj(*state);
	if (!state)
		return NULL;
	__drm_atomic_helper_bridge_duplicate_state(bridge, &state->base);
	state->transport = to_dsi_bridge_state(current_state)->transport;
	return &state->base;
}

static void dsi_mgr_bridge_destroy_state(struct drm_bridge *bridge,
					struct drm_bridge_state *state)
{
	kfree(to_dsi_bridge_state(state));
}

static int dsi_mgr_bridge_get_id(struct drm_bridge *bridge)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);
	return dsi_bridge->id;
}

static int dsi_mgr_bridge_power_on(struct drm_bridge *bridge)
{
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi1 = dsi_mgr_get_dsi(DSI_1);
	struct mipi_dsi_host *host = msm_dsi->host;
	struct msm_dsi_phy_shared_timings phy_shared_timings[DSI_MAX];
	bool is_bonded_dsi = IS_BONDED_DSI();
	int ret;

	DBG("id=%d", id);

	ret = dsi_mgr_phy_enable(id, phy_shared_timings);
	if (ret)
		goto phy_en_fail;

	ret = msm_dsi_host_power_on(host, &phy_shared_timings[id], is_bonded_dsi, msm_dsi->phy);
	if (ret) {
		pr_err("%s: power on host %d failed, %d\n", __func__, id, ret);
		goto host_on_fail;
	}

	if (is_bonded_dsi && msm_dsi1) {
		ret = msm_dsi_host_power_on(msm_dsi1->host,
				&phy_shared_timings[DSI_1], is_bonded_dsi, msm_dsi1->phy);
		if (ret) {
			pr_err("%s: power on host1 failed, %d\n",
							__func__, ret);
			goto host1_on_fail;
		}
	}

	if (to_dsi_bridge(bridge)->o82_panel) {
		struct msm_dsi_phy_clk_request clk_req = { 0 };

		if (!is_bonded_dsi || !msm_dsi1) {
			ret = -EINVAL;
			goto host1_on_fail;
		}
		/* Both hosts have enabled byte, pixel and byte-interface clocks. */
		msm_dsi_host_get_phy_clk_req(host, &clk_req, true);
		ret = msm_dsi_phy_sync_retime(msm_dsi->phy, msm_dsi1->phy, &clk_req);
		if (ret) {
			pr_err("%s: O82 post-link retime failed: %d\n", __func__, ret);
			goto retime_sync_fail;
		}
	}

	/*
	 * Enable before preparing the panel, disable after unpreparing, so
	 * that the panel can communicate over the DSI link.
	 */
	msm_dsi_host_enable_irq(host);
	if (is_bonded_dsi && msm_dsi1)
		msm_dsi_host_enable_irq(msm_dsi1->host);

	return 0;

retime_sync_fail:
	msm_dsi_host_power_off(msm_dsi1->host);
host1_on_fail:
	msm_dsi_host_power_off(host);
host_on_fail:
	dsi_mgr_phy_disable(id);
phy_en_fail:
	return ret;
}

static int dsi_mgr_bridge_power_off(struct drm_bridge *bridge)
{
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi1 = dsi_mgr_get_dsi(DSI_1);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool is_bonded_dsi = IS_BONDED_DSI();
	int ret;

	msm_dsi_host_disable_irq(host);
	if (is_bonded_dsi && msm_dsi1) {
		msm_dsi_host_disable_irq(msm_dsi1->host);
		ret = msm_dsi_host_power_off(msm_dsi1->host);
		if (ret)
			return ret;
	}
	ret = msm_dsi_host_power_off(host);
	if (ret)
		return ret;
	dsi_mgr_phy_disable(id);
	return 0;
}

static int dsi_mgr_bridge_enable_hosts(struct drm_bridge *bridge)
{
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi1 = dsi_mgr_get_dsi(DSI_1);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool is_bonded_dsi = IS_BONDED_DSI();
	int ret;

	ret = msm_dsi_host_enable(host);
	if (ret) {
		pr_err("%s: enable host %d failed, %d\n", __func__, id, ret);
		goto host_en_fail;
	}

	if (is_bonded_dsi && msm_dsi1) {
		ret = msm_dsi_host_enable(msm_dsi1->host);
		if (ret) {
			pr_err("%s: enable host1 failed, %d\n", __func__, ret);
			goto host1_en_fail;
		}
	}

	return 0;

host1_en_fail:
	msm_dsi_host_disable(host);
host_en_fail:
	return ret;
}

static int dsi_mgr_program_o82_raw_mode(struct drm_bridge *bridge,
				       struct drm_atomic_commit *commit)
{
	struct drm_connector_state *connector_state;
	struct drm_bridge_state *bridge_state;
	struct drm_crtc_state *crtc_state;
	struct drm_connector *connector;
	struct msm_dsi *left, *right;
	const struct drm_display_mode *mode;
	enum msm_dsi_video_transport transport;
	unsigned long byte_left, byte_right;

	if (!to_dsi_bridge(bridge)->o82_panel || !commit)
		return 0;
	bridge_state = drm_atomic_get_new_bridge_state(commit, bridge);
	if (!bridge_state)
		return 0;
	transport = to_dsi_bridge_state(bridge_state)->transport;
	if (!msm_dsi_video_is_uncompressed(transport))
		return 0;
	if (!IS_BONDED_DSI())
		return -EINVAL;

	left = dsi_mgr_get_dsi(DSI_0);
	right = dsi_mgr_get_dsi(DSI_1);
	connector = drm_atomic_get_new_connector_for_encoder(commit, bridge->encoder);
	if (!left || !right || !connector)
		return -EINVAL;

	connector_state = drm_atomic_get_new_connector_state(commit, connector);
	if (!connector_state || !connector_state->crtc)
		return -EINVAL;
	crtc_state = drm_atomic_get_new_crtc_state(commit, connector_state->crtc);
	if (!crtc_state || !crtc_state->active)
		return -EINVAL;

	mode = &crtc_state->adjusted_mode;
	if (msm_dsi_host_check_bonded_video_mode(left->host, mode, transport, &byte_left) != MODE_OK ||
	    msm_dsi_host_check_bonded_video_mode(right->host, mode, transport, &byte_right) != MODE_OK ||
	    byte_left != byte_right)
		return -EINVAL;

	/* The commit already reserved zero DSC. Program both stopped hosts
	 * before the panel bridge begins prepare and the encoder starts video.
	 */
	return msm_dsi_host_set_bonded_video_mode(left->host, right->host, mode, transport);
}

static void dsi_mgr_bridge_pre_enable(struct drm_bridge *bridge,
				      struct drm_atomic_commit *commit)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	int ret;

	if (dsi_bridge->o82_mode_set_failed || msm_dsi_host_dma_blocked(msm_dsi->host))
		return;
	if (IS_BONDED_DSI() && !IS_MASTER_DSI_LINK(id))
		return;

	ret = dsi_mgr_program_o82_raw_mode(bridge, commit);
	if (ret) {
		dsi_bridge->o82_mode_set_failed = true;
		dev_err(&msm_dsi->pdev->dev, "O82 uncompressed mode setup failed: %d\n", ret);
		return;
	}

	ret = dsi_mgr_bridge_power_on(bridge);
	if (ret) {
		dev_err(&msm_dsi->pdev->dev, "Power on failed: %d\n", ret);
		return;
	}

	if (dsi_bridge->o82_panel) {
		/* O82 reset, ON commands and PPS must precede video traffic. */
		dsi_bridge->powered = true;
		return;
	}

	if (dsi_mgr_bridge_enable_hosts(bridge))
		dsi_mgr_bridge_power_off(bridge);
}

static void dsi_mgr_bridge_enable(struct drm_bridge *bridge,
				      struct drm_atomic_commit *commit)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);

	if (!dsi_bridge->o82_panel || dsi_bridge->o82_mode_set_failed ||
	    !dsi_bridge->powered ||
	    !dsi_bridge->o82_panel->prepared)
		return;

	if (!dsi_mgr_bridge_enable_hosts(bridge))
		dsi_bridge->video_enabled = true;
}

static int dsi_mgr_bridge_stop_video(struct drm_bridge *bridge)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi1 = dsi_mgr_get_dsi(DSI_1);
	int ret;

	if (!dsi_bridge->video_enabled)
		return 0;
	if (IS_BONDED_DSI() && !msm_dsi1)
		return -ENODEV;
	if (msm_dsi_host_dma_blocked(msm_dsi->host) ||
	    (IS_BONDED_DSI() && msm_dsi_host_dma_blocked(msm_dsi1->host)))
		return -EIO;

	if (IS_BONDED_DSI() && msm_dsi1) {
		ret = msm_dsi_host_disable(msm_dsi1->host);
		if (ret) {
			pr_err("%s: host1 disable failed, %d\n", __func__, ret);
			return ret;
		}
	}
	ret = msm_dsi_host_disable(msm_dsi->host);
	if (ret) {
		pr_err("%s: host %d disable failed, %d\n", __func__, id, ret);
		return ret;
	}
	dsi_bridge->video_enabled = false;
	return 0;
}

void msm_dsi_manager_tpg_enable(void)
{
	struct msm_dsi *m_dsi = dsi_mgr_get_dsi(DSI_0);
	struct msm_dsi *s_dsi = dsi_mgr_get_dsi(DSI_1);

	/* if dual dsi, trigger tpg on master first then slave */
	if (m_dsi) {
		msm_dsi_host_test_pattern_en(m_dsi->host);
		if (IS_BONDED_DSI() && s_dsi)
			msm_dsi_host_test_pattern_en(s_dsi->host);
	}
}

static void dsi_mgr_bridge_post_disable(struct drm_bridge *bridge,
					struct drm_atomic_commit *commit)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi1 = dsi_mgr_get_dsi(DSI_1);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool is_bonded_dsi = IS_BONDED_DSI();
	int ret;

	DBG("id=%d", id);

	if (msm_dsi_host_dma_blocked(host))
		return;
	/*
	 * Do nothing with the host if it is slave-DSI in case of bonded DSI.
	 * It is safe to call dsi_mgr_phy_disable() here because a single PHY
	 * won't be diabled until both PHYs request disable.
	 */
	if (is_bonded_dsi && !IS_MASTER_DSI_LINK(id))
		goto disable_phy;

	if (dsi_bridge->o82_panel) {
		if (dsi_bridge->powered) {
			ret = dsi_mgr_bridge_stop_video(bridge);
			if (ret)
				return;
			msm_dsi_phy_pll_save_state(msm_dsi->phy);
			if (dsi_mgr_bridge_power_off(bridge))
				return;
			dsi_bridge->powered = false;
		}
		return;
	}

	ret = msm_dsi_host_disable(host);
	if (ret)
		pr_err("%s: host %d disable failed, %d\n", __func__, id, ret);

	if (is_bonded_dsi && msm_dsi1) {
		ret = msm_dsi_host_disable(msm_dsi1->host);
		if (ret)
			pr_err("%s: host1 disable failed, %d\n", __func__, ret);
	}

	msm_dsi_host_disable_irq(host);
	if (is_bonded_dsi && msm_dsi1)
		msm_dsi_host_disable_irq(msm_dsi1->host);

	/* Save PHY status if it is a clock source */
	msm_dsi_phy_pll_save_state(msm_dsi->phy);

	ret = msm_dsi_host_power_off(host);
	if (ret)
		pr_err("%s: host %d power off failed,%d\n", __func__, id, ret);

	if (is_bonded_dsi && msm_dsi1) {
		ret = msm_dsi_host_power_off(msm_dsi1->host);
		if (ret)
			pr_err("%s: host1 power off failed, %d\n",
								__func__, ret);
	}

disable_phy:
	dsi_mgr_phy_disable(id);
}

static void dsi_mgr_bridge_mode_set(struct drm_bridge *bridge,
		const struct drm_display_mode *mode,
		const struct drm_display_mode *adjusted_mode)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *other_dsi = dsi_mgr_get_other_dsi(id);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool is_bonded_dsi = IS_BONDED_DSI();

	DBG("set mode: " DRM_MODE_FMT, DRM_MODE_ARG(mode));

	if (is_bonded_dsi && !IS_MASTER_DSI_LINK(id))
		return;

	/* Queued live timing is owned by the commit tail, not a power modeset. */
	if (msm_dsi_manager_uke_dfps_pending(bridge->encoder))
		return;

	if (dsi_bridge->o82_panel && is_bonded_dsi && other_dsi) {
		int ret;

		if (qcom_uke_o82_raw_link_mode(adjusted_mode)) {
			dsi_bridge->o82_mode_set_failed = false;
			return;
		}

		ret = msm_dsi_host_set_bonded_video_mode(dsi_mgr_get_dsi(DSI_0)->host,
				dsi_mgr_get_dsi(DSI_1)->host, adjusted_mode,
				MSM_DSI_VIDEO_PANEL_DEFAULT);
		dsi_bridge->o82_mode_set_failed = ret != 0;
		if (ret)
			dev_err(&msm_dsi->pdev->dev, "O82 bonded mode update failed: %d\n", ret);
		return;
	}

	msm_dsi_host_set_display_mode(host, adjusted_mode);
	if (is_bonded_dsi && other_dsi)
		msm_dsi_host_set_display_mode(other_dsi->host, adjusted_mode);
}

static bool dsi_mgr_o82_fit(struct msm_dsi *dsi)
{
	struct device_node *panel;
	bool enabled;

	if (!IS_BONDED_DSI())
		return false;

	panel = of_graph_get_remote_node(dsi->pdev->dev.of_node, 1, -1);
	enabled = qcom_uke_o82_fit_panel(panel);
	of_node_put(panel);
	return enabled;
}

static enum drm_mode_status dsi_mgr_bridge_mode_valid(struct drm_bridge *bridge,
						      const struct drm_display_info *info,
						      const struct drm_display_mode *mode)
{
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct mipi_dsi_host *host = msm_dsi->host;
	struct platform_device *pdev = msm_dsi->pdev;
	struct dev_pm_opp *opp;
	unsigned long byte_clk_rate;
	struct device_node *panel;
	bool oem_modes, bonded = IS_BONDED_DSI();

	panel = of_graph_get_remote_node(pdev->dev.of_node, 1, -1);
	oem_modes = of_machine_is_compatible("xiaomi,uke") &&
		of_machine_is_compatible("qcom,sm7675") &&
		(of_device_is_compatible(panel, "xiaomi,o82-42-02-0b") ||
		 of_device_is_compatible(panel, "xiaomi,o82-36-02-0a")) &&
		of_property_read_bool(panel, "xiaomi,oem-refresh-modes");
	of_node_put(panel);
	if (oem_modes) {
		const struct drm_display_mode *scanout = qcom_uke_o82_render_scanout(mode);

		if (scanout && dsi_mgr_o82_fit(msm_dsi))
			mode = scanout;
	}
	if (oem_modes && !qcom_uke_o82_mode(mode))
		return MODE_BAD;

	if (oem_modes && bonded) {
		enum drm_mode_status status;

		status = msm_dsi_host_check_bonded_video_mode(host, mode,
				MSM_DSI_VIDEO_PANEL_DEFAULT, &byte_clk_rate);
		if (status != MODE_OK)
			return status;
	} else {
		byte_clk_rate = dsi_byte_clk_get_rate(host, bonded, mode);
	}

	opp = dev_pm_opp_find_freq_ceil(&pdev->dev, &byte_clk_rate);
	if (!IS_ERR(opp)) {
		dev_pm_opp_put(opp);
	} else if (PTR_ERR(opp) == -ERANGE) {
		/*
		 * An empty table is created by devm_pm_opp_set_clkname() even
		 * if there is none. Thus find_freq_ceil will still return
		 * -ERANGE in such case.
		 */
		if (dev_pm_opp_get_opp_count(&pdev->dev) != 0)
			return MODE_CLOCK_RANGE;
	} else {
		return MODE_ERROR;
	}

	return oem_modes && bonded ? MODE_OK : msm_dsi_host_check_dsc(host, mode);
}

static int dsi_mgr_bridge_attach(struct drm_bridge *bridge,
				 struct drm_encoder *encoder,
				 enum drm_bridge_attach_flags flags)
{
	int id = dsi_mgr_bridge_get_id(bridge);
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);

	return drm_bridge_attach(encoder, msm_dsi->next_bridge,
				 bridge, flags);
}

static int dsi_mgr_output_bits_show(struct seq_file *seq, void *unused)
{
	struct dsi_bridge *bridge = seq->private;
	bool bonded = IS_BONDED_DSI();
	struct msm_dsi *dsi = dsi_mgr_get_dsi(bonded ? DSI_0 : bridge->id);
	struct msm_dsi *peer = bonded ? dsi_mgr_get_dsi(DSI_1) : NULL;
	struct msm_dsi_output_bits bits = {};
	bool active;

	active = READ_ONCE(bridge->video_enabled) && dsi && (!bonded || peer) &&
		 msm_dsi_host_get_video_output_bits(dsi->host, peer ? peer->host : NULL, &bits);
	seq_printf(seq, "version=1 active=%u bpc=%u bpp=%u dsc_bpp_x16=%u\n",
		   active, bits.bpc, bits.bpc * 3, bits.dsc_bpp_x16);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(dsi_mgr_output_bits);

static void dsi_mgr_bridge_debugfs_init(struct drm_bridge *bridge,
				      struct dentry *root)
{
	struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);

	if (dsi_bridge->o82_panel)
		debugfs_create_file("output_bits", 0444, root, dsi_bridge,
				    &dsi_mgr_output_bits_fops);
}

static bool dsi_mgr_o82_raw_available(struct drm_bridge *bridge,
		const struct drm_display_mode *mode, enum msm_dsi_video_transport transport)
{
	struct drm_panel *panel = to_dsi_bridge(bridge)->o82_panel;
	struct msm_dsi *left = dsi_mgr_get_dsi(DSI_0);
	struct msm_dsi *right = dsi_mgr_get_dsi(DSI_1);
	unsigned long left_byte, right_byte;

	return IS_BONDED_DSI() && IS_SYNC_NEEDED() && left && right && panel &&
	       qcom_uke_o82_raw_trial_panel(panel->dev->of_node) &&
	       msm_dsi_host_check_bonded_video_mode(left->host, mode, transport,
						    &left_byte) == MODE_OK &&
	       msm_dsi_host_check_bonded_video_mode(right->host, mode, transport,
						    &right_byte) == MODE_OK &&
	       left_byte == right_byte;
}

static int dsi_mgr_bridge_atomic_check(struct drm_bridge *bridge,
		struct drm_bridge_state *bridge_state,
		struct drm_crtc_state *crtc_state,
		struct drm_connector_state *conn_state)
{
	const struct hdr_output_metadata *hdr;
	struct drm_property_blob *metadata = conn_state->hdr_output_metadata;
	struct dsi_bridge_state *state = to_dsi_bridge_state(bridge_state);
	const struct drm_display_mode *scanout;
	const struct drm_display_mode *cadence;
	const struct drm_display_mode *raw = NULL;

	if (!to_dsi_bridge(bridge)->o82_panel || !crtc_state)
		return 0;

	if (drm_atomic_crtc_needs_modeset(crtc_state)) {
		state->transport = MSM_DSI_VIDEO_PANEL_DEFAULT;
		if (READ_ONCE(o82_rgb101010_trial))
			raw = qcom_uke_o82_rgb101010_scanout(&crtc_state->mode);
		if (raw) {
			state->transport = MSM_DSI_VIDEO_UNCOMPRESSED_RGB101010;
		} else if (READ_ONCE(o82_rgb888_trial)) {
			raw = qcom_uke_o82_rgb888_scanout(&crtc_state->mode);
			if (raw)
				state->transport = MSM_DSI_VIDEO_UNCOMPRESSED_RGB888;
		}
	} else if (state->transport == MSM_DSI_VIDEO_UNCOMPRESSED_RGB101010) {
		raw = qcom_uke_o82_rgb101010_scanout(&crtc_state->mode);
	} else if (state->transport == MSM_DSI_VIDEO_UNCOMPRESSED_RGB888) {
		raw = qcom_uke_o82_rgb888_scanout(&crtc_state->mode);
	}

	if (msm_dsi_video_is_uncompressed(state->transport)) {
		if (!raw || metadata || crtc_state->vrr_enabled ||
		    !dsi_mgr_o82_raw_available(bridge, raw, state->transport))
			return -EOPNOTSUPP;
		drm_mode_copy(&crtc_state->adjusted_mode, raw);
		drm_mode_set_crtcinfo(&crtc_state->adjusted_mode, 0);
		return conn_state->abm_level > 4 ? -EINVAL : 0;
	}

	state->transport = MSM_DSI_VIDEO_PANEL_DEFAULT;
	scanout = qcom_uke_o82_render_scanout(&crtc_state->mode);
	cadence = qcom_uke_o82_dsc_cadence_scanout(&crtc_state->mode, scanout);
	if (cadence &&
	    (drm_atomic_crtc_needs_modeset(crtc_state) ? READ_ONCE(o82_dsc_cadence_trial) :
	     drm_mode_equal(&crtc_state->adjusted_mode, cadence))) {
		struct drm_panel *panel = to_dsi_bridge(bridge)->o82_panel;

		if (metadata || crtc_state->vrr_enabled || !IS_BONDED_DSI() ||
		    !IS_SYNC_NEEDED() || !qcom_uke_o82_raw_trial_panel(panel->dev->of_node))
			return -EOPNOTSUPP;
		scanout = cadence;
	}
	if (scanout) {
		struct msm_dsi *dsi = dsi_mgr_get_dsi(dsi_mgr_bridge_get_id(bridge));

		if (!dsi_mgr_o82_fit(dsi))
			return -EINVAL;

		drm_mode_copy(&crtc_state->adjusted_mode, scanout);
		drm_mode_set_crtcinfo(&crtc_state->adjusted_mode, 0);
	}
	if (conn_state->abm_level > 4)
		return -EINVAL;
	if (conn_state->abm_level && metadata) {
		if (metadata->length != sizeof(*hdr))
			return -EINVAL;
		hdr = metadata->data;
		if (hdr->metadata_type || hdr->hdmi_metadata_type1.metadata_type ||
		    hdr->hdmi_metadata_type1.eotf != HDMI_EOTF_TRADITIONAL_GAMMA_SDR)
			return -EOPNOTSUPP;
	}
	return 0;
}

static const struct drm_bridge_funcs dsi_mgr_bridge_funcs = {
	.debugfs_init = dsi_mgr_bridge_debugfs_init,
	.atomic_create_state = dsi_mgr_bridge_create_state,
	.atomic_destroy_state = dsi_mgr_bridge_destroy_state,
	.atomic_duplicate_state = dsi_mgr_bridge_duplicate_state,
	.attach = dsi_mgr_bridge_attach,
	.atomic_pre_enable = dsi_mgr_bridge_pre_enable,
	.atomic_enable = dsi_mgr_bridge_enable,
	.atomic_post_disable = dsi_mgr_bridge_post_disable,
	.atomic_check = dsi_mgr_bridge_atomic_check,
	.mode_set = dsi_mgr_bridge_mode_set,
	.mode_valid = dsi_mgr_bridge_mode_valid,
};

struct drm_dsc_config *msm_dsi_manager_dsc_for_state(struct drm_encoder *encoder,
		struct drm_atomic_commit *commit, struct drm_dsc_config *dsc)
{
	struct drm_bridge_state *state;
	struct drm_bridge *bridge;
	struct msm_dsi *dsi;

	if (!commit || !IS_BONDED_DSI())
		return dsc;

	bridge = drm_bridge_chain_get_first_bridge(encoder);
	if (!bridge)
		return dsc;

	if (bridge->funcs == &dsi_mgr_bridge_funcs && to_dsi_bridge(bridge)->o82_panel) {
		state = drm_atomic_get_new_bridge_state(commit, bridge);
		dsi = dsi_mgr_get_dsi(dsi_mgr_bridge_get_id(bridge));
		if (state && dsi) {
			if (msm_dsi_video_is_uncompressed(to_dsi_bridge_state(state)->transport))
				dsc = NULL;
			else
				dsc = msm_dsi_host_get_panel_dsc_config(dsi->host);
		}
	}
	drm_bridge_put(bridge);
	return dsc;
}

int msm_dsi_manager_uke_video_stop(struct drm_encoder *encoder)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	int ret = 0;

	if (bridge && bridge->funcs == &dsi_mgr_bridge_funcs) {
		struct dsi_bridge *dsi_bridge = to_dsi_bridge(bridge);

		/* INTF must stop before DSI reset; panel OFF still needs LP clocks. */
		if (dsi_bridge->o82_panel && dsi_bridge->powered)
			ret = dsi_mgr_bridge_stop_video(bridge);
	}
	drm_bridge_put(bridge);
	return ret;
}

int qcom_uke_dsi_abm_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel,
		int (*apply)(struct drm_panel *panel, unsigned int level))
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	int ret = 0;

	if (!dsi || !panel || !master || !master->host ||
	    dsi->host != master->host || !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    (!of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-42-02-0b") &&
	     !of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-36-02-0a")))
		return -EOPNOTSUPP;
	mutex_lock(&uke_dfps_panel_lock);
	if (msm_dsim_glb.uke_abm_panel && msm_dsim_glb.uke_abm_panel != panel) {
		ret = -EBUSY;
	} else {
		msm_dsim_glb.uke_abm_panel = apply ? panel : NULL;
		msm_dsim_glb.uke_abm_apply = apply;
	}
	mutex_unlock(&uke_dfps_panel_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_abm_register);

int msm_dsi_manager_uke_abm_apply(struct drm_encoder *encoder, unsigned int level)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct dsi_bridge *b;
	int ret = -EOPNOTSUPP;

	if (level > 4)
		goto out;
	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED())
		goto out;
	b = to_dsi_bridge(bridge);
	mutex_lock(&uke_dfps_panel_lock);
	if (IS_MASTER_DSI_LINK(b->id) && b->powered && b->video_enabled &&
	    b->o82_panel && msm_dsim_glb.uke_abm_panel == b->o82_panel &&
	    msm_dsim_glb.uke_abm_apply && !msm_dsi_manager_uke_dfps_failed())
		ret = msm_dsim_glb.uke_abm_apply(b->o82_panel, level);
	mutex_unlock(&uke_dfps_panel_lock);
out:
	drm_bridge_put(bridge);
	return ret;
}

int qcom_uke_dsi_dfps_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel, const struct qcom_uke_o82_dfps_ops *ops)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	int ret = 0;

	if (!dsi || !panel || !master || dsi->host != master->host ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    (!of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-42-02-0b") &&
	     !of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-36-02-0a")) ||
	    !of_property_read_bool(dsi->dev.of_node, "xiaomi,oem-refresh-modes") ||
	    (ops && (!ops->check || !ops->apply)))
		return -EOPNOTSUPP;
	mutex_lock(&uke_dfps_panel_lock);
	if (msm_dsim_glb.uke_dfps_panel && msm_dsim_glb.uke_dfps_panel != panel) {
		ret = -EBUSY;
	} else {
		/* Unregister waits for the last callback before panel removal. */
		msm_dsim_glb.uke_dfps_panel = ops ? panel : NULL;
		msm_dsim_glb.uke_dfps_ops = ops;
	}
	mutex_unlock(&uke_dfps_panel_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_dfps_register);

int msm_dsi_manager_uke_dfps_panel(struct drm_encoder *encoder,
		const struct drm_display_mode *old, const struct drm_display_mode *new,
		bool before)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct dsi_bridge *b;
	int ret = -EOPNOTSUPP;

	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs)
		goto out;
	b = to_dsi_bridge(bridge);
	mutex_lock(&uke_dfps_panel_lock);
	if (msm_dsim_glb.uke_dfps_panel == b->o82_panel &&
	    msm_dsim_glb.uke_dfps_ops && !msm_dsi_manager_uke_dfps_failed())
		ret = msm_dsim_glb.uke_dfps_ops->apply(b->o82_panel, old, new, before);
	mutex_unlock(&uke_dfps_panel_lock);
out:
	drm_bridge_put(bridge);
	return ret;
}

bool msm_dsi_manager_uke_dfps_failed(void)
{
	return READ_ONCE(msm_dsim_glb.uke_dfps_failed);
}

void msm_dsi_manager_uke_dfps_fail(void)
{
	/* No teardown or reprobe after an unproved live timing latch. */
	WRITE_ONCE(msm_dsim_glb.uke_dfps_failed, true);
}

bool msm_dsi_manager_uke_dfps_pending(struct drm_encoder *encoder)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct msm_dsi *master, *slave;
	struct dsi_bridge *b;
	bool pending = false;

	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    msm_dsi_manager_uke_dfps_failed())
		goto out;
	b = to_dsi_bridge(bridge);
	if (!IS_MASTER_DSI_LINK(b->id))
		goto out;
	master = dsi_mgr_get_dsi(b->id);
	slave = dsi_mgr_get_other_dsi(b->id);
	pending = master && slave && msm_dsi_host_uke_dfps_pending(master->host) &&
		msm_dsi_host_uke_dfps_pending(slave->host);
out:
	drm_bridge_put(bridge);
	return pending;
}

bool msm_dsi_manager_uke_keep_video(struct drm_encoder *encoder)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct dsi_bridge *b;
	bool ready = false;

	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    msm_dsi_manager_uke_dfps_failed())
		goto out;

	b = to_dsi_bridge(bridge);
	mutex_lock(&uke_dfps_panel_lock);
	ready = IS_MASTER_DSI_LINK(b->id) && b->powered && b->video_enabled &&
		b->o82_panel && b->o82_panel->prepared &&
		msm_dsim_glb.uke_dfps_panel == b->o82_panel &&
		dsi_mgr_get_dsi(b->id) && dsi_mgr_get_other_dsi(b->id);
	mutex_unlock(&uke_dfps_panel_lock);
out:
	drm_bridge_put(bridge);
	return ready;
}

bool msm_dsi_manager_uke_dfps_prepare(struct drm_encoder *encoder,
		const struct drm_display_mode *old, const struct drm_display_mode *new)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct dsi_bridge *b;
	struct msm_dsi *master, *slave;
	bool prepared = false;

	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    msm_dsi_manager_uke_dfps_failed() || !qcom_uke_o82_live_change(old, new))
		goto out;
	b = to_dsi_bridge(bridge);
	if (!b->o82_panel || !b->o82_panel->prepared || !b->powered ||
	    !b->video_enabled || !IS_MASTER_DSI_LINK(b->id))
		goto out;
	mutex_lock(&uke_dfps_panel_lock);
	if (msm_dsim_glb.uke_dfps_panel != b->o82_panel ||
	    !msm_dsim_glb.uke_dfps_ops ||
	    !msm_dsim_glb.uke_dfps_ops->check(b->o82_panel, old, new)) {
		mutex_unlock(&uke_dfps_panel_lock);
		goto out;
	}
	mutex_unlock(&uke_dfps_panel_lock);
	master = dsi_mgr_get_dsi(b->id);
	slave = dsi_mgr_get_other_dsi(b->id);
	if (!master || !slave)
		goto out;
	if (msm_dsi_host_uke_dfps_queue(master->host, old, new))
		goto out;
	if (msm_dsi_host_uke_dfps_queue(slave->host, old, new)) {
		/* Nothing was written; the ordinary full modeset is still safe. */
		msm_dsi_host_uke_dfps_cancel(master->host);
		goto out;
	}
	prepared = true;
out:
	drm_bridge_put(bridge);
	return prepared;
}

bool msm_dsi_manager_uke_avr_check(struct drm_encoder *encoder,
		const struct drm_display_mode *mode)
{
	struct drm_bridge *bridge = drm_bridge_chain_get_first_bridge(encoder);
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);
	struct dsi_bridge *b;
	bool supported = false;

	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() || !master || !slave ||
	    msm_dsi_manager_uke_dfps_failed() ||
	    !msm_dsi_host_uke_avr_check(master->host, mode) ||
	    !msm_dsi_host_uke_avr_check(slave->host, mode))
		goto out;
	b = to_dsi_bridge(bridge);
	mutex_lock(&uke_dfps_panel_lock);
	supported = b->o82_panel && IS_MASTER_DSI_LINK(b->id) &&
		msm_dsim_glb.uke_dfps_panel == b->o82_panel && msm_dsim_glb.uke_dfps_ops;
	mutex_unlock(&uke_dfps_panel_lock);
out:
	drm_bridge_put(bridge);
	return supported;
}

int msm_dsi_manager_uke_avr_set(bool enable)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);

	if (!IS_BONDED_DSI() || !IS_SYNC_NEEDED() || !master || !slave)
		return -EPIPE;
	return msm_dsi_host_uke_avr_pair(master->host, slave->host, enable);
}

int msm_dsi_manager_uke_dfps_stage(void)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);

	if (!master || !slave)
		return -EPIPE;
	return msm_dsi_host_uke_dfps_pair(master->host, slave->host, false);
}

int msm_dsi_manager_uke_dfps_complete(void)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);

	if (!master || !slave)
		return -EPIPE;
	return msm_dsi_host_uke_dfps_pair(master->host, slave->host, true);
}

static struct drm_panel *dsi_mgr_o82_panel(struct msm_dsi *msm_dsi)
{
	struct device_node *node;
	struct drm_panel *panel = NULL;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !(msm_dsi_host_get_mode_flags(msm_dsi->host) & MIPI_DSI_MODE_VIDEO))
		return NULL;

	node = of_graph_get_remote_node(msm_dsi->pdev->dev.of_node, 1, -1);
	if (of_device_is_compatible(node, "xiaomi,o82-36-02-0a") ||
	    of_device_is_compatible(node, "xiaomi,o82-42-02-0b"))
		panel = of_drm_find_panel(node);
	of_node_put(node);
	return panel;
}

/* initialize bridge */
int msm_dsi_manager_connector_init(struct msm_dsi *msm_dsi,
				   struct drm_encoder *encoder)
{
	struct drm_device *dev = msm_dsi->dev;
	struct drm_bridge *bridge;
	struct dsi_bridge *dsi_bridge;
	struct drm_connector *connector;
	int ret;

	dsi_bridge = devm_drm_bridge_alloc(msm_dsi->dev->dev, struct dsi_bridge, base,
					   &dsi_mgr_bridge_funcs);
	if (IS_ERR(dsi_bridge))
		return PTR_ERR(dsi_bridge);

	dsi_bridge->id = msm_dsi->id;
	dsi_bridge->o82_panel = dsi_mgr_o82_panel(msm_dsi);
	if (IS_ERR(dsi_bridge->o82_panel))
		return PTR_ERR(dsi_bridge->o82_panel);

	bridge = &dsi_bridge->base;

	ret = devm_drm_bridge_add(msm_dsi->dev->dev, bridge);
	if (ret)
		return ret;

	ret = drm_bridge_attach(encoder, bridge, NULL, DRM_BRIDGE_ATTACH_NO_CONNECTOR);
	if (ret)
		return ret;

	connector = drm_bridge_connector_init(dev, encoder);
	if (IS_ERR(connector)) {
		DRM_ERROR("Unable to create bridge connector\n");
		return PTR_ERR(connector);
	}
	if (dsi_bridge->o82_panel) {
		if (!connector->state) {
			struct drm_connector_state *state;

			state = connector->funcs->atomic_create_state(connector);
			if (IS_ERR(state))
				return PTR_ERR(state);
			connector->state = state;
		}
		/* O82 has one qualified transport depth, including DSC input. */
		ret = drm_connector_attach_max_bpc_property(connector, 10, 10);
		if (ret)
			return ret;

		ret = drm_connector_attach_vrr_capable_property(connector);
		if (ret)
			return ret;
		ret = drm_connector_attach_abm_property(connector);
		if (ret)
			return ret;
		uke_panel_register(connector);
	}

	return 0;
}

void qcom_uke_dsi_update_vrr(struct mipi_dsi_device *dsi,
		struct drm_connector *connector)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_drm_private *priv = connector->dev->dev_private;
	struct drm_encoder *encoder;
	struct drm_display_mode *mode;
	unsigned int min_hz = 0, max_hz = 0, floor;

	if (!connector->vrr_capable_property)
		return;
	drm_connector_set_vrr_capable_property(connector, false);
	connector->display_info.monitor_range.min_vfreq = 0;
	connector->display_info.monitor_range.max_vfreq = 0;
	if (!dsi || !master || dsi->host != master->host ||
	    !priv->kms->funcs->get_vrr_min_hz)
		return;
	drm_connector_for_each_possible_encoder(connector, encoder) {
		list_for_each_entry(mode, &connector->probed_modes, head) {
			floor = priv->kms->funcs->get_vrr_min_hz(encoder, mode);
			if (!floor)
				continue;
			if (min_hz && min_hz != floor)
				return;
			min_hz = floor;
			max_hz = max_t(unsigned int, max_hz, drm_mode_vrefresh(mode));
		}
	}
	if (!min_hz || max_hz <= min_hz)
		return;
	connector->display_info.monitor_range.min_vfreq = min_hz;
	connector->display_info.monitor_range.max_vfreq = max_hz;
	drm_connector_set_vrr_capable_property(connector, true);
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_update_vrr);

int qcom_uke_dsi_pen_clear_batch(struct mipi_dsi_device *dsi,
		const struct mipi_dsi_msg *msgs)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_CLOCK_MASTER);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_CLOCK_SLAVE);

	if (!dsi || !msgs || !master || !slave || dsi->host != master->host ||
	    !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    msm_dsi_manager_uke_dfps_failed())
		return -EOPNOTSUPP;
	return msm_dsi_host_cmd_pen_clear(master->host, slave->host, msgs);
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_pen_clear_batch);

int qcom_uke_dsi_tp_fps_batch(struct mipi_dsi_device *dsi,
			      const struct mipi_dsi_msg *msgs)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_0);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_1);

	if (!dsi || !msgs || !dsi->host || !master || !slave ||
	    !master->host || !slave->host ||
	    dsi->host != master->host || !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    IS_ERR_OR_NULL(dsi_mgr_o82_panel(master)))
		return -EOPNOTSUPP;
	return msm_dsi_host_cmd_tp_fps(master->host, slave->host, msgs);
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_tp_fps_batch);

int qcom_uke_dsi_on_batch(struct mipi_dsi_device *dsi,
			 const struct mipi_dsi_msg *msgs, unsigned int count)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_0);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_1);

	if (!dsi || !msgs || !dsi->host || !master || !slave ||
	    !master->host || !slave->host ||
	    dsi->host != master->host || !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    IS_ERR_OR_NULL(dsi_mgr_o82_panel(master)) ||
	    (!of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-42-02-0b") &&
	     !of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-36-02-0a")) ||
	    (!of_property_read_bool(dsi->dev.of_node, "xiaomi,initial-120hz-only") &&
	     !of_property_read_bool(dsi->dev.of_node, "xiaomi,oem-refresh-modes")))
		return -EOPNOTSUPP;
	return msm_dsi_host_cmd_on_batch(master->host, slave->host, msgs, count);
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_on_batch);

int qcom_uke_dsi_lp_batch(struct mipi_dsi_device *dsi,
			 const struct mipi_dsi_msg *msgs, unsigned int count)
{
	struct msm_dsi *master = dsi_mgr_get_dsi(DSI_0);
	struct msm_dsi *slave = dsi_mgr_get_dsi(DSI_1);

	if (!dsi || !msgs || !dsi->host || !master || !slave ||
	    !master->host || !slave->host ||
	    dsi->host != master->host || !IS_BONDED_DSI() || !IS_SYNC_NEEDED() ||
	    IS_ERR_OR_NULL(dsi_mgr_o82_panel(master)) ||
	    (!of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-42-02-0b") &&
	     !of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-36-02-0a")) ||
	    (!of_property_read_bool(dsi->dev.of_node, "xiaomi,initial-120hz-only") &&
	     !of_property_read_bool(dsi->dev.of_node, "xiaomi,oem-refresh-modes")))
		return -EOPNOTSUPP;
	return msm_dsi_host_cmd_lp_batch(master->host, slave->host, msgs, count);
}
EXPORT_SYMBOL_GPL(qcom_uke_dsi_lp_batch);

int msm_dsi_manager_cmd_xfer(int id, const struct mipi_dsi_msg *msg)
{
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi0 = dsi_mgr_get_dsi(DSI_0);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool is_read = (msg->rx_buf && msg->rx_len);
	bool need_sync = (IS_SYNC_NEEDED() && !is_read);
	int ret;

	if (!msg->tx_buf || !msg->tx_len)
		return 0;

	/* In bonded master case, panel requires the same commands sent to
	 * both DSI links. Host issues the command trigger to both links
	 * when DSI_1 calls the cmd transfer function, no matter it happens
	 * before or after DSI_0 cmd transfer.
	 */
	if (need_sync && (id == DSI_0))
		return is_read ? msg->rx_len : msg->tx_len;

	if (need_sync && IS_BONDED_DSI() && id == DSI_1 && msm_dsi0 &&
	    !IS_ERR_OR_NULL(dsi_mgr_o82_panel(msm_dsi0)))
		return msm_dsi_host_cmd_broadcast(msm_dsi0->host, host, msg);

	if (need_sync && msm_dsi0) {
		ret = msm_dsi_host_xfer_prepare(msm_dsi0->host, msg);
		if (ret) {
			pr_err("%s: failed to prepare non-trigger host, %d\n",
				__func__, ret);
			return ret;
		}
	}
	ret = msm_dsi_host_xfer_prepare(host, msg);
	if (ret) {
		pr_err("%s: failed to prepare host, %d\n", __func__, ret);
		goto restore_host0;
	}

	ret = is_read ? msm_dsi_host_cmd_rx(host, msg) :
			msm_dsi_host_cmd_tx(host, msg);

	msm_dsi_host_xfer_restore(host, msg);

restore_host0:
	if (need_sync && msm_dsi0)
		msm_dsi_host_xfer_restore(msm_dsi0->host, msg);

	return ret;
}

bool msm_dsi_manager_cmd_xfer_trigger(int id, u32 dma_base, u32 len,
				    bool is_read)
{
	struct msm_dsi *msm_dsi = dsi_mgr_get_dsi(id);
	struct msm_dsi *msm_dsi0 = dsi_mgr_get_dsi(DSI_0);
	struct mipi_dsi_host *host = msm_dsi->host;
	bool need_sync = IS_SYNC_NEEDED() && !is_read;

	if (need_sync && (id == DSI_0))
		return false;

	if (need_sync && msm_dsi0)
		msm_dsi_host_cmd_xfer_commit(msm_dsi0->host, dma_base, len);

	msm_dsi_host_cmd_xfer_commit(host, dma_base, len);

	return true;
}

int msm_dsi_manager_register(struct msm_dsi *msm_dsi)
{
	struct msm_dsi_manager *msm_dsim = &msm_dsim_glb;
	int id = msm_dsi->id;
	int ret;

	if (id >= DSI_MAX) {
		pr_err("%s: invalid id %d\n", __func__, id);
		return -EINVAL;
	}

	if (msm_dsim->dsi[id]) {
		pr_err("%s: dsi%d already registered\n", __func__, id);
		return -EBUSY;
	}

	msm_dsim->dsi[id] = msm_dsi;

	ret = dsi_mgr_parse_of(msm_dsi->pdev->dev.of_node, id);
	if (ret) {
		pr_err("%s: failed to parse OF DSI info\n", __func__);
		goto fail;
	}

	ret = dsi_mgr_setup_components(id);
	if (ret) {
		pr_err("%s: failed to register mipi dsi host for DSI %d: %d\n",
			__func__, id, ret);
		goto fail;
	}

	return 0;

fail:
	msm_dsim->dsi[id] = NULL;
	return ret;
}

void msm_dsi_manager_unregister(struct msm_dsi *msm_dsi)
{
	struct msm_dsi_manager *msm_dsim = &msm_dsim_glb;

	if (msm_dsi->host)
		msm_dsi_host_unregister(msm_dsi->host);

	if (msm_dsi->id >= 0)
		msm_dsim->dsi[msm_dsi->id] = NULL;
}

bool msm_dsi_is_bonded_dsi(struct msm_dsi *msm_dsi)
{
	return IS_BONDED_DSI();
}

bool msm_dsi_is_master_dsi(struct msm_dsi *msm_dsi)
{
	return IS_MASTER_DSI_LINK(msm_dsi->id);
}

const char *msm_dsi_get_te_source(struct msm_dsi *msm_dsi)
{
	return msm_dsi->te_source;
}
