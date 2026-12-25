// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2025 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <drm/drm_edid.h>
#include <drm/drm_fixed.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_modeset_lock.h>
#include <drm/uke-o82-fit.h>
#include <drm/display/drm_dp_mst_helper.h>
#include <linux/pm_runtime.h>
#include <linux/debugfs.h>
#include <linux/math64.h>
#include <linux/moduleparam.h>
#include <linux/seq_file.h>

#include "dp_mst_drm.h"
#include "dp_panel.h"
#include "dp_utils.h"
#include "msm_drv.h"

#define to_dp_mst_connector(x) \
		container_of((x), struct msm_dp_mst_connector, connector)

#define MSM_DP_MST_HPD_IRQ_MAX_TRIES 30
#define MSM_DP_MST_8B10B_PAYLOAD_SLOTS 63

static bool uke_dsi_dsc_sharing;
module_param(uke_dsi_dsc_sharing, bool, 0444);
MODULE_PARM_DESC(uke_dsi_dsc_sharing,
		 "Enable alpha Uke MST borrowing of the detached DSI DSC pair (default: off)");

static bool dp_mst_dsc_adaptive_bpp;
module_param(dp_mst_dsc_adaptive_bpp, bool, 0600);
MODULE_PARM_DESC(dp_mst_dsc_adaptive_bpp,
		 "Use 12 bpp RGB DSC when the negotiated MST path and all payloads allow it");

struct msm_dp_mst_connector {
	struct drm_connector connector;
	struct drm_dp_mst_port *mst_port;
	struct msm_dp_mst *dp_mst;
	/* Populated at EDID probe and protected by mst_lock. */
	struct drm_dp_aux *dsc_aux;
	u8 dsc_caps[DP_DSC_RECEIVER_CAP_SIZE];
};

/* Selected bpp belongs to the connector atomic state, never the shared SST panel. */
struct msm_dp_mst_connector_state {
	struct drm_connector_state base;
	unsigned int bpp;
	struct msm_dp_dsc_config dsc;
	struct drm_dp_aux *dsc_aux;
	u8 fec;
};

#define to_mst_state(x) container_of(x, struct msm_dp_mst_connector_state, base)

struct msm_dp_mst_encoder {
	struct drm_encoder *enc;
	int stream_id;
	struct msm_dp_panel *dp_panel;
	struct drm_dp_aux *decoder_aux;
};

struct msm_dp_mst {
	struct drm_dp_mst_topology_mgr mst_mgr;
	struct drm_property *max_bpc_property;
	struct msm_dp_mst_encoder mst_encoders[DP_STREAM_MAX];
	struct msm_dp *msm_dp;
	struct msm_dp_link *link;
	struct drm_dp_aux *dp_aux;
	bool root_decoder_enabled;
	bool root_decoder_programmed;
	u32 max_streams;
	/* Serializes concurrent stream link-state access across streams. */
	struct mutex mst_lock;
	/* Serializes HPD IRQ handling between IRQ handler and poll_hpd_irq. */
	struct mutex hpd_irq_lock;
};

static int msm_dp_mst_output_bits_show(struct seq_file *seq, void *unused)
{
	struct msm_dp_mst_connector *conn = seq->private;
	struct msm_dp_mst *mst = conn->dp_mst;
	unsigned int bpp = 0, dsc_bpp = 0;
	unsigned int i;

	guard(mutex)(&mst->mst_lock);
	for (i = 0; i < mst->max_streams; i++) {
		struct msm_dp_panel *panel = mst->mst_encoders[i].dp_panel;

		if (panel && panel->connector == &conn->connector && panel->stream_active) {
			bpp = panel->msm_dp_mode.bpp;
			if (panel->dsc_active)
				dsc_bpp = panel->dsc.dsc.bits_per_pixel;
			break;
		}
	}
	seq_printf(seq, "version=1 active=%u bpc=%u bpp=%u dsc_bpp_x16=%u\n",
		   !!bpp, bpp / 3, bpp, dsc_bpp);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(msm_dp_mst_output_bits);

static int msm_dp_mst_cec_tunneling_show(struct seq_file *seq, void *unused)
{
	struct msm_dp_mst_connector *conn = seq->private;
	struct msm_dp *dp = conn->dp_mst->msm_dp;
	struct device *dev = &dp->pdev->dev;
	u8 capability;
	int ret;

	if (!READ_ONCE(dp->mst_active))
		return -ENOTCONN;
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;
	if (READ_ONCE(dp->mst_active))
		ret = drm_dp_dpcd_read_byte(&conn->mst_port->aux, DP_CEC_TUNNELING_CAPABILITY,
					    &capability);
	else
		ret = -ENOTCONN;
	if (!ret && !READ_ONCE(dp->mst_active))
		ret = -ENOTCONN;
	pm_runtime_put_autosuspend(dev);
	if (ret)
		return ret;
	seq_printf(seq, "%u\n", !!(capability & DP_CEC_TUNNELING_CAPABLE));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(msm_dp_mst_cec_tunneling);

static void msm_dp_mst_debugfs_init(struct drm_connector *connector, struct dentry *root)
{
	debugfs_create_file("output_bits", 0444, root, to_dp_mst_connector(connector),
			    &msm_dp_mst_output_bits_fops);
	if (IS_ENABLED(CONFIG_DRM_DISPLAY_DP_AUX_CEC))
		debugfs_create_file("cec_tunneling", 0444, root, to_dp_mst_connector(connector),
				    &msm_dp_mst_cec_tunneling_fops);
}

static void dp_mst_connector_destroy(struct drm_connector *connector)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);

	drm_connector_cleanup(connector);
	drm_dp_mst_put_port_malloc(mst_conn->mst_port);
	kfree(mst_conn);
}

static void msm_dp_mst_connector_destroy_state(struct drm_connector *connector,
					       struct drm_connector_state *state)
{
	__drm_atomic_helper_connector_destroy_state(state);
	kfree(to_mst_state(state));
}

static void msm_dp_mst_connector_reset(struct drm_connector *connector)
{
	struct msm_dp_mst_connector_state *state;

	if (connector->state)
		msm_dp_mst_connector_destroy_state(connector, connector->state);
	connector->state = NULL;
	state = kzalloc_obj(*state);
	if (!state)
		return;
	__drm_atomic_helper_connector_reset(connector, &state->base);
	state->bpp = 24;
}

static struct drm_connector_state *
msm_dp_mst_connector_duplicate_state(struct drm_connector *connector)
{
	struct msm_dp_mst_connector_state *state;

	if (!connector->state)
		return NULL;
	state = kmemdup(to_mst_state(connector->state), sizeof(*state), GFP_KERNEL);
	if (!state)
		return NULL;
	__drm_atomic_helper_connector_duplicate_state(connector, &state->base);
	return &state->base;
}

static const struct drm_connector_funcs msm_dp_drm_mst_connector_funcs = {
	.debugfs_init = msm_dp_mst_debugfs_init,
	.reset = msm_dp_mst_connector_reset,
	.destroy = dp_mst_connector_destroy,
	.fill_modes = drm_helper_probe_single_connector_modes,
	.atomic_duplicate_state = msm_dp_mst_connector_duplicate_state,
	.atomic_destroy_state = msm_dp_mst_connector_destroy_state,
};

unsigned int msm_dp_mst_output_bpc(const struct msm_dp *dp,
				    const struct drm_connector *connector)
{
	unsigned int bpp;

	if (!dp || !dp->mst_active || !connector || !connector->state ||
	    connector->funcs != &msm_dp_drm_mst_connector_funcs ||
	    to_dp_mst_connector(connector)->dp_mst->msm_dp != dp)
		return 0;
	bpp = to_mst_state(connector->state)->bpp;
	return bpp == 24 || bpp == 30 ? bpp / 3 : 0;
}

/* DP MST Connector OPs */
static int
msm_dp_mst_connector_detect(struct drm_connector *connector,
			    struct drm_modeset_acquire_ctx *ctx,
			    bool force)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct msm_dp *dp_display = mst->msm_dp;
	struct device *dev = &dp_display->pdev->dev;
	enum drm_connector_status status = connector_status_disconnected;
	int ret;

	if (!READ_ONCE(dp_display->mst_active))
		return status;

	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return status;

	if (READ_ONCE(dp_display->mst_active))
		status = drm_dp_mst_detect_port(connector, ctx, &mst->mst_mgr,
						mst_conn->mst_port);

	pm_runtime_put_autosuspend(dev);

	return status;
}

static void msm_dp_mst_probe_dsc(struct msm_dp_mst_connector *conn, bool connected)
{
	struct msm_dp_mst *mst = conn->dp_mst;
	struct drm_dp_mst_port *port = conn->mst_port;
	struct drm_dp_aux *aux = NULL;
	u8 caps[DP_DSC_RECEIVER_CAP_SIZE];

	/* The caller holds the same runtime PM reference as the EDID read. */
	if (connected && READ_ONCE(mst->msm_dp->mst_active) &&
	    READ_ONCE(mst->msm_dp->mst_fec_cap)) {
		aux = drm_dp_mst_dsc_aux_for_port(port);
		/* Only accept a leaf or the physical branch, with no passthrough hop. */
		if (!aux || (aux != &port->aux && aux != mst->dp_aux) ||
		    port->passthrough_aux || !READ_ONCE(mst->msm_dp->mst_active) ||
		    drm_dp_dpcd_read_data(aux, DP_DSC_SUPPORT, caps, sizeof(caps)) < 0 ||
		    !drm_dp_sink_supports_dsc(caps))
			aux = NULL;
	}
	guard(mutex)(&mst->mst_lock);
	if (!READ_ONCE(mst->msm_dp->mst_active))
		aux = NULL;
	conn->dsc_aux = aux;
	if (aux)
		memcpy(conn->dsc_caps, caps, sizeof(caps));
	else
		memset(conn->dsc_caps, 0, sizeof(conn->dsc_caps));
}

static int msm_dp_mst_connector_get_modes(struct drm_connector *connector)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct msm_dp *dp = mst->msm_dp;
	struct device *dev = &dp->pdev->dev;
	const struct drm_edid *drm_edid = NULL;
	int rc;

	/* A cache miss may use remote DDC. Detection has already dropped its
	 * own PM reference, and a disconnect can race either AUX transaction.
	 */
	if (!READ_ONCE(dp->mst_active) || pm_runtime_resume_and_get(dev) < 0)
		goto clear;

	if (READ_ONCE(dp->mst_active))
		drm_edid = drm_dp_mst_edid_read(connector, &mst->mst_mgr, mst_conn->mst_port);
	if (drm_edid)
		msm_dp_mst_probe_dsc(mst_conn, true);
	pm_runtime_put_autosuspend(dev);

	if (drm_edid && READ_ONCE(dp->mst_active) &&
	    !drm_edid_connector_update(connector, drm_edid)) {
		rc = drm_edid_connector_add_modes(connector);
		drm_edid_free(drm_edid);
		return rc;
	}
	drm_edid_free(drm_edid);
clear:
	msm_dp_mst_probe_dsc(mst_conn, false);
	drm_edid_connector_update(connector, NULL);
	return 0;
}

static int msm_dp_mst_payload_pbn(const struct drm_display_mode *mode, int bpp_x16,
				  int slices, unsigned int lanes, bool fec)
{
	unsigned long flags = DRM_DP_BW_OVERHEAD_MST | DRM_DP_BW_OVERHEAD_SSC_REF_CLK;
	int overhead;

	if (!fec)
		return drm_dp_calc_pbn_mode(mode->clock, bpp_x16);
	flags |= DRM_DP_BW_OVERHEAD_FEC;
	if (slices)
		flags |= DRM_DP_BW_OVERHEAD_DSC;
	overhead = drm_dp_bw_overhead(lanes, mode->hdisplay, slices, bpp_x16, flags);
	if (!overhead)
		return -EINVAL;
	return DIV64_U64_ROUND_UP((u64)mode->clock * bpp_x16 * 64 * overhead,
				  16ULL * 1000000 * 8 * 54 * 1000);
}

static int msm_dp_mst_select_bpp(const struct drm_display_info *info,
				 unsigned int max_bpc,
				 const struct drm_display_mode *mode,
				 const struct msm_dp_link_info *caps, int full_pbn,
				 bool fec, fixed20_12 *pbn_div)
{
	unsigned int rate = READ_ONCE(caps->rate);
	unsigned int lanes = READ_ONCE(caps->num_lanes);
	fixed20_12 slot_bw;
	int bpp, pbn;

	if (mode->clock <= 0 || mode->clock > DP_MAX_PIXEL_CLK_KHZ || full_pbn <= 0)
		return -EINVAL;
	if (drm_mode_is_420_only(info, mode))
		return -EOPNOTSUPP;
	if (!rate || !lanes)
		return -ENOLINK;
	bpp = msm_dp_utils_select_bpp(info->bpc, max_bpc,
		mode->clock, rate, lanes, false, false,
		info->is_hdmi ? info->max_tmds_clock : 0);
	if (bpp < 0)
		return bpp;
	/* Slot zero is the MTP header on the 8b/10b link. */
	slot_bw = drm_dp_get_vc_payload_bw(rate, lanes);
	for (; bpp >= 24; bpp -= 6) {
		pbn = msm_dp_mst_payload_pbn(mode, bpp << 4, 0, lanes, fec);
		if (pbn > 0 && pbn <= full_pbn &&
		    dfixed_const(pbn) <= slot_bw.full * MSM_DP_MST_8B10B_PAYLOAD_SLOTS) {
			if (pbn_div)
				*pbn_div = slot_bw;
			return bpp;
		}
	}
	return -ENOSPC;
}

static int msm_dp_mst_prepare_dsc(struct msm_dp_mst_connector *conn,
				  const struct drm_display_mode *mode,
				  bool twelve_bpp, struct msm_dp_dsc_config *dsc,
				  struct drm_dp_aux **aux)
{
	struct msm_dp_mst *mst = conn->dp_mst;
	const struct drm_display_info *info = &conn->connector.display_info;
	u8 fec = READ_ONCE(mst->msm_dp->mst_fec_cap);
	unsigned int rate = READ_ONCE(mst->link->link_caps.rate);
	unsigned int lanes = READ_ONCE(mst->link->link_caps.num_lanes);
	int pbn, ret;

	guard(mutex)(&mst->mst_lock);
	if (!fec || !conn->dsc_aux || (info->bpc && info->bpc < 8) ||
	    mode->clock <= 0 || mode->clock > DP_MAX_PIXEL_CLK_KHZ ||
	    drm_mode_is_420_only(info, mode) ||
	    (info->is_hdmi && !msm_dp_utils_tmds_fits(mode->clock, 24, info->max_tmds_clock, false)))
		return -EOPNOTSUPP;
	if (twelve_bpp)
		ret = msm_dp_dsc_prepare_mst_12bpp(conn->dsc_caps, fec, mode, rate, lanes, dsc);
	else
		ret = msm_dp_dsc_prepare(conn->dsc_caps, fec, mode, 8, rate, lanes, dsc);
	if (ret)
		return ret;
	pbn = msm_dp_mst_payload_pbn(mode, dsc->dsc.bits_per_pixel, dsc->dsc.slice_count, lanes, true);
	if (pbn <= 0 || pbn > READ_ONCE(conn->mst_port->full_pbn) ||
	    dfixed_const(pbn) > drm_dp_get_vc_payload_bw(rate, lanes).full * MSM_DP_MST_8B10B_PAYLOAD_SLOTS)
		return -ENOSPC;
	*aux = conn->dsc_aux;
	return pbn;
}

static enum drm_mode_status msm_dp_mst_connector_mode_valid(struct drm_connector *connector,
							    const struct drm_display_mode *mode)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	const struct drm_display_info *info = &connector->display_info;
	struct msm_dp_dsc_config dsc;
	struct drm_dp_aux *aux;
	bool automatic = mst->msm_dp->mst_lid_policy;

	if (drm_connector_is_unregistered(connector))
		return MODE_OK;
	if (drm_mode_is_420_only(info, mode))
		return MODE_NO_420;

	/* Advertise only modes feasible at the same SDR floor as atomic_check. */
	if (msm_dp_mst_select_bpp(info, 8, mode, &mst->link->link_caps,
				  mst_conn->mst_port->full_pbn,
				  !automatic && READ_ONCE(mst->msm_dp->mst_fec_cap), NULL) < 0) {
		if (msm_dp_mst_prepare_dsc(mst_conn, mode, false, &dsc, &aux) > 0)
			return MODE_OK;
		return MODE_CLOCK_HIGH;
	}

	return msm_dp_display_mode_valid(mst->msm_dp, info, mode);
}

static int msm_dp_mst_connector_atomic_check(struct drm_connector *connector,
					     struct drm_atomic_commit *state)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;

	struct drm_connector_state *old = drm_atomic_get_old_connector_state(state, connector);
	struct drm_connector_state *next = drm_atomic_get_new_connector_state(state, connector);
	struct drm_crtc_state *crtc_state;

	if (next && next->crtc && old && old->max_requested_bpc != next->max_requested_bpc) {
		crtc_state = drm_atomic_get_crtc_state(state, next->crtc);
		if (IS_ERR(crtc_state))
			return PTR_ERR(crtc_state);
		crtc_state->mode_changed = true;
	}
	return drm_dp_atomic_release_time_slots(state, &mst->mst_mgr, mst_conn->mst_port);
}

static struct msm_dp_panel *msm_dp_mst_panel_from_encoder(struct msm_dp_mst *mst,
							   struct drm_encoder *enc)
{
	int i;

	for (i = 0; i < mst->max_streams; i++) {
		if (mst->mst_encoders[i].enc == enc)
			return mst->mst_encoders[i].dp_panel;
	}
	return NULL;
}

struct drm_dsc_config *msm_dp_mst_get_dsc_config(struct msm_dp *dp,
				struct drm_encoder *encoder, struct drm_atomic_commit *state)
{
	struct msm_dp_dsc_config *dsc;

	if (state) {
		struct drm_connector *connector = drm_atomic_get_new_connector_for_encoder(state, encoder);
		struct drm_connector_state *conn_state;

		if (!connector || connector->funcs != &msm_dp_drm_mst_connector_funcs)
			return NULL;
		conn_state = drm_atomic_get_new_connector_state(state, connector);
		if (!conn_state)
			return NULL;
		dsc = &to_mst_state(conn_state)->dsc;
	} else {
		struct msm_dp_panel *panel = msm_dp_mst_panel_from_encoder(dp->msm_dp_mst, encoder);

		if (!panel || !READ_ONCE(panel->dsc_active))
			return NULL;
		dsc = &panel->dsc;
	}
	return dsc->dsc.bits_per_pixel ? &dsc->dsc : NULL;
}

static int msm_dp_mst_decoder_enable(struct msm_dp_mst *mst, struct msm_dp_panel *panel,
				    struct drm_dp_aux *aux)
{
	bool root = aux == mst->dp_aux;
	u8 status;
	int ret;

	lockdep_assert_held(&mst->mst_lock);
	if (root && mst->root_decoder_enabled)
		return 0;
	mst->mst_encoders[panel->stream_id].decoder_aux = aux;
	if (root)
		mst->root_decoder_programmed = true;
	ret = drm_dp_dpcd_write_byte(aux, DP_DSC_ENABLE, DP_DECOMPRESSION_EN);
	if (ret)
		return ret;
	ret = drm_dp_dpcd_read_byte(aux, DP_DSC_ENABLE, &status);
	if (ret)
		return ret;
	if (!(status & DP_DECOMPRESSION_EN))
		return -EIO;
	if (root)
		mst->root_decoder_enabled = true;
	return 0;
}

static void msm_dp_mst_decoder_release(struct msm_dp_mst *mst, struct msm_dp_panel *panel)
{
	struct drm_dp_aux *aux = mst->mst_encoders[panel->stream_id].decoder_aux;
	bool plugged = msm_dp_display_is_plugged(mst->msm_dp);

	lockdep_assert_held(&mst->mst_lock);
	WRITE_ONCE(panel->dsc_active, false);
	mst->mst_encoders[panel->stream_id].decoder_aux = NULL;
	if (plugged && aux && aux != mst->dp_aux)
		drm_dp_dpcd_write_byte(aux, DP_DSC_ENABLE, 0);

	/* Clearing decompression on the shared branch can disturb other streams. */
	if (mst->root_decoder_programmed && !mst->msm_dp->active_stream_cnt) {
		if (plugged)
			drm_dp_dpcd_write_byte(mst->dp_aux, DP_DSC_ENABLE, 0);
		mst->root_decoder_enabled = false;
		mst->root_decoder_programmed = false;
	}
}

static void msm_dp_mst_remove_payload(struct msm_dp_mst *mst,
				      struct drm_dp_mst_topology_state *mst_state,
				      struct msm_dp_panel *panel)
{
	struct msm_dp_panel *dp_panel;
	struct drm_dp_mst_atomic_payload *payload;
	int i;

	msm_dp_display_set_stream_info(mst->msm_dp, panel, 0, 0, 0);

	/* Apply the slot shift to the remaining payloads. */
	for (i = 0; i < mst->max_streams; i++) {
		dp_panel = mst->mst_encoders[i].dp_panel;
		if (dp_panel == panel || !dp_panel->connector)
			continue;

		payload = drm_atomic_get_mst_payload_state(mst_state,
				to_dp_mst_connector(dp_panel->connector)->mst_port);
		if (!payload || payload->vc_start_slot < 0)
			continue;

		msm_dp_display_set_stream_info(mst->msm_dp, dp_panel,
					       payload->vc_start_slot,
					       payload->time_slots, payload->pbn);
	}
}

static int msm_dp_mst_encoder_stream_id(struct msm_dp_mst *mst,
					struct drm_encoder *enc)
{
	int i;

	for (i = 0; i < mst->max_streams; i++) {
		if (mst->mst_encoders[i].enc == enc)
			return mst->mst_encoders[i].stream_id;
	}
	return -1;
}

int msm_dp_mst_stream_enable(struct drm_encoder *encoder,
			      struct drm_atomic_commit *state)
{
	struct drm_connector *connector =
		drm_atomic_get_new_connector_for_encoder(state, encoder);
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst_connector_state *conn_state =
		to_mst_state(drm_atomic_get_new_connector_state(state, connector));
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct msm_dp *dp_display = mst->msm_dp;
	struct msm_dp_panel *panel = msm_dp_mst_panel_from_encoder(mst, encoder);
	struct drm_dp_mst_port *port = mst_conn->mst_port;
	struct drm_dp_mst_topology_state *mst_state =
		drm_atomic_get_new_mst_topology_state(state, &mst->mst_mgr);
	struct drm_dp_mst_atomic_payload *payload =
		drm_atomic_get_mst_payload_state(mst_state, port);
	int rc;
	bool payload_started = false;
	bool trial_stream = false;

	guard(mutex)(&mst->mst_lock);

	if (panel->connector)
		return -EBUSY;
	drm_connector_get(connector);
	panel->connector = connector;
	if (conn_state->fec && !READ_ONCE(dp_display->mst_fec_cap)) {
		rc = -EAGAIN;
		goto failed;
	}

	rc = msm_dp_display_set_mode_helper(dp_display, state, encoder, panel);
	if (rc) {
		drm_err(dp_display->drm_dev,
			"[MST] stream:%u set_mode failed rc=%d\n", panel->stream_id, rc);
		goto failed;
	}
	panel->dsc = conn_state->dsc;

	trial_stream = !!conn_state->fec;
	rc = msm_dp_display_prepare_link(dp_display, conn_state->fec);
	if (rc) {
		drm_err(dp_display->drm_dev,
			"[MST] stream:%u prepare_link failed rc=%d\n", panel->stream_id, rc);
		goto failed;
	}

	drm_dp_mst_update_slots(mst_state, DP_CAP_ANSI_8B10B);
	payload_started = true;
	rc = drm_dp_add_payload_part1(&mst->mst_mgr, mst_state, payload);
	if (rc)
		goto failed;

	msm_dp_display_set_stream_info(mst->msm_dp, panel,
				       payload->vc_start_slot,
				       payload->time_slots, payload->pbn);
	drm_dbg_kms(dp_display->drm_dev,
		    "[MST] stream:%u timeslots vc_start:%d slots:%d pbn:%d\n",
		    panel->stream_id, payload->vc_start_slot,
		    payload->time_slots, payload->pbn);

	rc = msm_dp_display_enable_helper(dp_display, panel, conn_state->fec);
	if (rc)
		goto failed;

	rc = drm_dp_check_act_status(&mst->mst_mgr);
	if (rc)
		goto failed;

	/* The receiver can decode this payload once source FEC is active. */
	if (conn_state->dsc_aux) {
		rc = msm_dp_mst_decoder_enable(mst, panel, conn_state->dsc_aux);
		if (rc)
			goto failed;
	}

	rc = drm_dp_add_payload_part2(&mst->mst_mgr, payload);
	if (rc)
		goto failed;
	WRITE_ONCE(panel->dsc_active, !!conn_state->dsc_aux);

	msm_dp_display_set_link_failure(dp_display, false);
	return 0;

failed:
	if (payload_started && payload->payload_allocation_status != DRM_DP_MST_PAYLOAD_ALLOCATION_NONE) {
		drm_dp_remove_payload_part1(&mst->mst_mgr, mst_state, payload);
		drm_dp_remove_payload_part2(&mst->mst_mgr, mst_state, payload, payload);
		msm_dp_mst_remove_payload(mst, mst_state, panel);
	}
	msm_dp_display_atomic_post_disable_helper(dp_display, panel);
	msm_dp_mst_decoder_release(mst, panel);
	if (payload_started && msm_dp_display_is_plugged(dp_display) && msm_dp_display_mst_send_act(dp_display, panel))
		drm_err(dp_display->drm_dev, "MST payload rollback ACT failed\n");
	msm_dp_display_unprepare(dp_display);
	if (trial_stream && !dp_display->active_stream_cnt && rc != -EAGAIN) {
		WRITE_ONCE(dp_display->mst_fec_cap, 0);
		drm_warn(dp_display->drm_dev, "MST DSC/FEC trial failed (%d), retrying without compression\n", rc);
	}
	panel->connector = NULL;
	drm_connector_put(connector);
	msm_dp_display_set_link_failure(dp_display, true);
	return rc;
}

void msm_dp_mst_stream_disable(struct drm_encoder *encoder,
			       struct drm_atomic_commit *state)
{
	struct drm_connector *connector = drm_atomic_get_old_connector_for_encoder(state, encoder);
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct msm_dp_panel *panel = msm_dp_mst_panel_from_encoder(mst, encoder);
	struct drm_dp_mst_topology_state *old_mst_state =
		drm_atomic_get_old_mst_topology_state(state, &mst->mst_mgr);
	struct drm_dp_mst_topology_state *new_mst_state =
		drm_atomic_get_new_mst_topology_state(state, &mst->mst_mgr);
	struct drm_dp_mst_atomic_payload *old_payload =
		drm_atomic_get_mst_payload_state(old_mst_state, mst_conn->mst_port);
	struct drm_dp_mst_atomic_payload *new_payload =
		drm_atomic_get_mst_payload_state(new_mst_state, mst_conn->mst_port);

	guard(mutex)(&mst->mst_lock);

	if (panel->connector != connector)
		return;
	drm_dp_remove_payload_part1(&mst->mst_mgr, new_mst_state, new_payload);

	drm_dp_remove_payload_part2(&mst->mst_mgr, new_mst_state, old_payload, new_payload);

	msm_dp_mst_remove_payload(mst, new_mst_state, panel);
	drm_dbg_kms(mst->msm_dp->drm_dev,
		    "[MST] stream:%u timeslots vc_start:%d slots:%d pbn:%d\n",
		    panel->stream_id, new_payload->vc_start_slot,
		    new_payload->time_slots, new_payload->pbn);

	if (!msm_dp_display_is_plugged(mst->msm_dp))
		return;

	msm_dp_display_disable_helper(mst->msm_dp, panel);

	drm_dp_check_act_status(&mst->mst_mgr);
}

void msm_dp_mst_stream_post_disable(struct drm_encoder *encoder,
				    struct drm_atomic_commit *state)
{
	struct drm_connector *connector = drm_atomic_get_old_connector_for_encoder(state, encoder);
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct msm_dp_panel *panel = msm_dp_mst_panel_from_encoder(mst, encoder);

	guard(mutex)(&mst->mst_lock);

	if (panel->connector != connector)
		return;
	msm_dp_display_atomic_post_disable_helper(mst->msm_dp, panel);
	msm_dp_mst_decoder_release(mst, panel);

	msm_dp_display_unprepare(mst->msm_dp);

	panel->connector = NULL;

	drm_connector_put(connector);
}

int msm_dp_mst_stream_atomic_check(struct drm_encoder *enc,
				   struct drm_crtc_state *crtc_state,
				   struct drm_connector_state *conn_state)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(conn_state->connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct drm_dp_mst_topology_state *mst_state;
	struct drm_dp_mst_atomic_payload *payload;
	struct msm_dp_mst_connector_state *stream = to_mst_state(conn_state);
	struct msm_dp_dsc_config dsc;
	struct drm_dp_aux *aux = NULL;
	const struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	bool fec = READ_ONCE(mst->msm_dp->mst_fec_cap);
	fixed20_12 pbn_div = {};
	int bpp, pbn = 0, compressed_pbn, slots;

	if (!conn_state->crtc)
		return 0;

	if (!drm_atomic_crtc_needs_modeset(crtc_state) || !crtc_state->active)
		return 0;
	if (conn_state->hdr_output_metadata || conn_state->colorspace)
		return -EOPNOTSUPP;
	if (mst->msm_dp->mst_lid_policy)
		return 0;
	bpp = msm_dp_mst_select_bpp(&conn_state->connector->display_info,
				    conn_state->max_requested_bpc ?: 8,
				    mode,
				    &mst->link->link_caps, mst_conn->mst_port->full_pbn,
				    fec, &pbn_div);
	if (bpp > 0)
		pbn = msm_dp_mst_payload_pbn(mode, bpp << 4, 0, READ_ONCE(mst->link->link_caps.num_lanes), fec);
	/* Keep small streams uncompressed and leave DSC resources for the panel. */
	if (fec && (bpp < 0 || dfixed_const(pbn) > pbn_div.full * (MSM_DP_MST_8B10B_PAYLOAD_SLOTS / 2))) {
		compressed_pbn = msm_dp_mst_prepare_dsc(mst_conn, mode, false, &dsc, &aux);
		if (compressed_pbn > 0) {
			bpp = 24;
			pbn = compressed_pbn;
			pbn_div = drm_dp_get_vc_payload_bw(READ_ONCE(mst->link->link_caps.rate),
						    READ_ONCE(mst->link->link_caps.num_lanes));
		}
	}
	if (bpp < 0)
		return bpp;
	if (pbn <= 0 || !pbn_div.full)
		return -ENOLINK;

	mst_state = drm_atomic_get_mst_topology_state(crtc_state->state, &mst->mst_mgr);
	if (IS_ERR(mst_state))
		return PTR_ERR(mst_state);

	mst_state->pbn_div = pbn_div;

	slots = drm_dp_atomic_find_time_slots(crtc_state->state, &mst->mst_mgr,
					      mst_conn->mst_port, pbn);
	if (slots < 0)
		return slots;
	payload = drm_atomic_get_mst_payload_state(mst_state, mst_conn->mst_port);
	if (WARN_ON_ONCE(!payload))
		return -EINVAL;
	payload->dsc_enabled = !!aux;

	/* The global DRM MST check still enforces aggregate topology bandwidth. */
	stream->bpp = bpp;
	stream->fec = READ_ONCE(mst->msm_dp->mst_fec_cap);
	stream->dsc_aux = aux;
	if (aux)
		stream->dsc = dsc;
	else
		memset(&stream->dsc, 0, sizeof(stream->dsc));
	return 0;
}

static bool msm_dp_mst_plan_needs_modeset(struct drm_atomic_commit *state,
					 struct msm_dp_mst *mst, u32 changing_crtcs,
					 bool panel_attaching)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *conn;
	bool changed = false;

	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(conn, &iter) {
		struct drm_connector_state *conn_state;

		if (conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		conn_state = conn->state;
		if (!conn_state || !conn_state->crtc)
			continue;

		/* A newly routed panel may need blocks owned by a DP stream. */
		if ((changing_crtcs & drm_crtc_mask(conn_state->crtc)) ||
		    (panel_attaching && to_mst_state(conn_state)->dsc_aux)) {
			changed = true;
			break;
		}
	}
	drm_connector_list_iter_end(&iter);
	return changed;
}

static int msm_dp_mst_lid_keep_raw_companion(struct msm_dp_mst *mst,
					     struct drm_atomic_commit *state,
					     u32 changing_crtcs);

int msm_dp_mst_add_lid_affected(struct msm_dp *dp, struct drm_atomic_commit *state)
{
	struct drm_connector_state *old_conn, *new_conn;
	struct drm_crtc_state *old_crtc, *new_crtc;
	struct drm_connector_list_iter iter;
	struct msm_dp_mst *mst;
	struct drm_connector *conn;
	struct drm_crtc *crtc;
	u32 changing_crtcs = 0;
	bool mst_route_changed = false;
	bool panel_attaching = false;
	int i, ret;

	if (!dp || !dp->mst_lid_policy || !READ_ONCE(dp->mst_active))
		return 0;
	mst = dp->msm_dp_mst;

	for_each_oldnew_crtc_in_state(state, crtc, old_crtc, new_crtc, i)
		if (old_crtc->enable != new_crtc->enable || new_crtc->mode_changed ||
		    new_crtc->connectors_changed || !drm_mode_equal(&old_crtc->mode, &new_crtc->mode))
			changing_crtcs |= drm_crtc_mask(crtc);

	for_each_oldnew_connector_in_state(state, conn, old_conn, new_conn, i) {
		if (conn->connector_type == DRM_MODE_CONNECTOR_DSI) {
			panel_attaching |= !old_conn->crtc && new_conn->crtc;
			continue;
		}
		if (conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		mst_route_changed |= old_conn->crtc != new_conn->crtc ||
			old_conn->max_requested_bpc != new_conn->max_requested_bpc ||
			old_conn->color_format != new_conn->color_format;
	}

	if (!mst_route_changed && !changing_crtcs && !panel_attaching)
		return 0;

	/* Pull both states into the transaction even if only one needs a modeset. */
	ret = drm_modeset_lock(&state->dev->mode_config.connection_mutex, state->acquire_ctx);
	if (ret)
		return ret;
	if (!mst_route_changed &&
	    !msm_dp_mst_plan_needs_modeset(state, mst, changing_crtcs, panel_attaching))
		return 0;

	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(conn, &iter) {
		struct drm_connector_state *conn_state;
		struct drm_crtc_state *crtc_state;

		if (conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		conn_state = drm_atomic_get_new_connector_state(state, conn) ?: conn->state;
		if (!conn_state || !conn_state->crtc)
			continue;
		conn_state = drm_atomic_get_connector_state(state, conn);
		if (IS_ERR(conn_state)) {
			ret = PTR_ERR(conn_state);
			break;
		}
		crtc_state = drm_atomic_get_crtc_state(state, conn_state->crtc);
		if (IS_ERR(crtc_state)) {
			ret = PTR_ERR(crtc_state);
			break;
		}
	}
	drm_connector_list_iter_end(&iter);
	if (ret)
		return ret;

	if (!mst_route_changed && !panel_attaching) {
		ret = msm_dp_mst_lid_keep_raw_companion(mst, state, changing_crtcs);
		if (ret)
			return ret < 0 ? ret : 0;
	}

	/* Shared FEC or DSC changes still require all live bridges to be rebuilt. */
	for_each_new_connector_in_state(state, conn, new_conn, i) {
		if (!new_conn->crtc || conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		new_crtc = drm_atomic_get_new_crtc_state(state, new_conn->crtc);
		if (new_crtc)
			new_crtc->mode_changed = true;
	}

	return 0;
}

/* Use the same atomic display state for payload admission and block routing. */
static int msm_dp_mst_dsi_pair_needed(struct drm_atomic_commit *state)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *conn;
	bool saw_dsi = false;
	int ret;

	if (!state)
		return 1;

	ret = drm_modeset_lock(&state->dev->mode_config.connection_mutex,
			       state->acquire_ctx);
	if (ret)
		return ret;

	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(conn, &iter) {
		struct drm_connector_state *conn_state;
		struct drm_crtc_state *crtc_state;

		if (conn->connector_type != DRM_MODE_CONNECTOR_DSI)
			continue;
		saw_dsi = true;
		conn_state = drm_atomic_get_new_connector_state(state, conn) ?: conn->state;
		if (!conn_state) {
			ret = 1;
			break;
		}
		if (!conn_state->crtc)
			continue;

		/* ACTIVE-only blanking still needs the pair on panel wake. */
		crtc_state = drm_atomic_get_new_crtc_state(state, conn_state->crtc);
		if (!crtc_state || !qcom_uke_o82_raw_link_mode(&crtc_state->adjusted_mode)) {
			ret = 1;
			break;
		}
	}
	drm_connector_list_iter_end(&iter);
	return ret ?: !saw_dsi;
}

bool msm_dp_mst_keeps_dsi_dsc(const struct msm_dp *dp,
			     struct drm_atomic_commit *state)
{
	return dp && dp->mst_lid_policy && READ_ONCE(dp->mst_active) &&
	       !uke_dsi_dsc_sharing && msm_dp_mst_dsi_pair_needed(state) != 0;
}

static int msm_dp_mst_dsc_budget(struct drm_atomic_commit *state,
				 unsigned int total, unsigned int panel_blocks)
{
	int needed;

	if (!panel_blocks)
		return total;
	needed = msm_dp_mst_dsi_pair_needed(state);
	if (needed < 0)
		return needed;
	return needed ? total - min(total, panel_blocks) : total;
}

enum msm_dp_mst_lid_format {
	MSM_DP_MST_RAW,
	MSM_DP_MST_RAW_FEC,
	MSM_DP_MST_DSC,
	MSM_DP_MST_FORMATS,
};

struct msm_dp_mst_lid_stream {
	struct msm_dp_mst_connector *conn;
	struct msm_dp_mst_connector_state *state;
	const struct drm_display_mode *mode;
	struct msm_dp_dsc_config dsc;
	struct drm_dp_aux *aux;
	int bpp[MSM_DP_MST_FORMATS];
	int pbn[MSM_DP_MST_FORMATS];
	unsigned int blocks, path_pbn;
	bool modeset;
};

static enum msm_dp_mst_lid_format msm_dp_mst_lid_format(unsigned int mask,
							unsigned int stream)
{
	if (!mask)
		return MSM_DP_MST_RAW;
	return mask & BIT(stream) ? MSM_DP_MST_DSC : MSM_DP_MST_RAW_FEC;
}

struct msm_dp_mst_lid_budget {
	fixed20_12 pbn_div;
	unsigned int slots, blocks, shared_pbn;
};

static bool msm_dp_mst_lid_plan_fits(const struct msm_dp_mst_lid_stream *streams,
				    unsigned int count, unsigned int mask,
				    const struct msm_dp_mst_lid_budget *budget)
{
	unsigned int blocks = 0, slots = 0, total_pbn = 0, i;

	for (i = 0; i < count; i++) {
		enum msm_dp_mst_lid_format format = msm_dp_mst_lid_format(mask, i);
		int pbn = streams[i].pbn[format];

		if (pbn <= 0 || (unsigned int)pbn > streams[i].path_pbn)
			return false;
		total_pbn += pbn;
		slots += DIV_ROUND_UP(dfixed_const(pbn), budget->pbn_div.full);
		if (format == MSM_DP_MST_DSC)
			blocks += streams[i].blocks;
	}

	return slots <= budget->slots && blocks <= budget->blocks &&
	       total_pbn <= budget->shared_pbn;
}

static int msm_dp_mst_lid_port_order(const struct drm_dp_mst_port *a,
				     const struct drm_dp_mst_port *b)
{
	int ret = memcmp(a->parent->rad, b->parent->rad, sizeof(a->parent->rad));

	if (ret)
		return ret;
	if (a->parent->lct != b->parent->lct)
		return (int)a->parent->lct - b->parent->lct;
	return (int)a->port_num - b->port_num;
}

static unsigned int msm_dp_mst_lid_first_dsc(const struct msm_dp_mst_lid_stream *streams)
{
	if (streams[0].blocks != streams[1].blocks)
		return streams[0].blocks > streams[1].blocks ? BIT(0) : BIT(1);
	if (streams[0].mode->clock != streams[1].mode->clock)
		return streams[0].mode->clock > streams[1].mode->clock ? BIT(0) : BIT(1);
	return msm_dp_mst_lid_port_order(streams[0].conn->mst_port,
					 streams[1].conn->mst_port) <= 0 ? BIT(0) : BIT(1);
}

static int msm_dp_mst_lid_select_dsc(const struct msm_dp_mst_lid_stream *streams,
				    unsigned int count, const struct msm_dp_mst_lid_budget *budget)
{
	unsigned int priorities[] = { BIT(0) | BIT(1), 0, 0 };
	unsigned int i;

	/*
	 * Raw was checked before preparing DSC. For two demanding sinks prefer
	 * both decoders, then the wider/faster mode and its companion in that order.
	 * Evaluating a row does not reserve slots or program the link.
	 */
	if (count == 1)
		return msm_dp_mst_lid_plan_fits(streams, count, BIT(0), budget) ? 1 : -ENOSPC;

	priorities[1] = msm_dp_mst_lid_first_dsc(streams);
	priorities[2] = priorities[0] ^ priorities[1];
	for (i = 0; i < ARRAY_SIZE(priorities); i++)
		if (msm_dp_mst_lid_plan_fits(streams, count, priorities[i], budget))
			return priorities[i];
	return -ENOSPC;
}

static void msm_dp_mst_lid_upgrade_dsc(struct msm_dp_mst_lid_stream *streams,
				       unsigned int count, unsigned int mask,
				       const struct msm_dp_mst_lid_budget *budget)
{
	unsigned int first = count == 2 && msm_dp_mst_lid_first_dsc(streams) == BIT(1);
	unsigned int i;

	for (i = 0; i < count; i++) {
		unsigned int index = (first + i) % count;
		struct msm_dp_mst_lid_stream *stream = &streams[index];
		struct msm_dp_dsc_config candidate;
		struct drm_dp_aux *aux;
		int old_pbn, pbn;

		if (!(mask & BIT(index)) || !stream->modeset)
			continue;
		pbn = msm_dp_mst_prepare_dsc(stream->conn, stream->mode, true, &candidate, &aux);
		if (pbn <= 0)
			continue;

		old_pbn = stream->pbn[MSM_DP_MST_DSC];
		stream->pbn[MSM_DP_MST_DSC] = pbn;
		if (!msm_dp_mst_lid_plan_fits(streams, count, mask, budget)) {
			stream->pbn[MSM_DP_MST_DSC] = old_pbn;
			continue;
		}
		stream->dsc = candidate;
		stream->aux = aux;
	}
}

static int msm_dp_mst_lid_path_pbn(const struct drm_dp_mst_topology_mgr *mgr,
				  const struct drm_dp_mst_port *port, unsigned int *pbn)
{
	*pbn = UINT_MAX;
	for (;;) {
		const struct drm_dp_mst_branch *branch = port->parent;

		if (!branch || port->input || port->pdt == DP_PEER_DEVICE_NONE)
			return -ENOLINK;
		*pbn = min_t(unsigned int, *pbn, READ_ONCE(port->full_pbn));
		if (branch == mgr->mst_primary)
			return *pbn ? 0 : -ENOSPC;
		port = branch->port_parent;
		if (!port || port->mstb != branch)
			return -ENOLINK;
	}
}

static const struct drm_dp_mst_port *
msm_dp_mst_lid_shared_port(const struct drm_dp_mst_port *left,
			  const struct drm_dp_mst_port *right)
{
	const struct drm_dp_mst_branch *a = left->parent, *b = right->parent;

	/* Both paths were verified to meet at the current root. */
	while (a != b) {
		if (a->lct >= b->lct)
			a = a->port_parent->parent;
		else
			b = b->port_parent->parent;
	}
	return a->port_parent;
}

static int msm_dp_mst_lid_snapshot_budget(struct drm_dp_mst_topology_mgr *mgr,
					 const struct drm_dp_mst_topology_state *topology,
					 struct msm_dp_mst_lid_stream *streams,
					 unsigned int count,
					 struct msm_dp_mst_lid_budget *budget)
{
	const struct drm_dp_mst_atomic_payload *payload;
	const struct drm_dp_mst_port *shared;
	unsigned int i;
	int ret;

	if (count > mgr->max_payloads)
		return -ENOSPC;

	/* The modeset must include every live payload before changing shared FEC. */
	list_for_each_entry(payload, &topology->payloads, next) {
		if (payload->delete || !payload->pbn)
			continue;
		for (i = 0; i < count; i++)
			if (payload->port == streams[i].conn->mst_port)
				break;
		if (i == count)
			return -EINVAL;
	}

	guard(mutex)(&mgr->lock);
	if (!mgr->mst_primary)
		return -ENOLINK;
	for (i = 0; i < count; i++) {
		ret = msm_dp_mst_lid_path_pbn(mgr, streams[i].conn->mst_port, &streams[i].path_pbn);
		if (ret)
			return ret;
	}
	budget->shared_pbn = UINT_MAX;
	if (count == 2) {
		shared = msm_dp_mst_lid_shared_port(streams[0].conn->mst_port,
						   streams[1].conn->mst_port);
		if (shared)
			return msm_dp_mst_lid_path_pbn(mgr, shared, &budget->shared_pbn);
	}
	return 0;
}

static void msm_dp_mst_lid_raw_format(struct msm_dp_mst_lid_stream *stream,
				      const struct msm_dp_link_info *caps, bool fec)
{
	enum msm_dp_mst_lid_format format = fec ? MSM_DP_MST_RAW_FEC : MSM_DP_MST_RAW;
	struct drm_connector_state *conn_state = &stream->state->base;
	int bpp;

	bpp = msm_dp_mst_select_bpp(&stream->conn->connector.display_info,
				    conn_state->max_requested_bpc ?: 8, stream->mode, caps,
				    READ_ONCE(stream->conn->mst_port->full_pbn), fec, NULL);
	if (bpp <= 0)
		return;
	stream->bpp[format] = bpp;
	stream->pbn[format] = msm_dp_mst_payload_pbn(stream->mode, bpp << 4, 0,
						     READ_ONCE(caps->num_lanes), fec);
}

static bool msm_dp_mst_lid_raw_matches(const struct msm_dp_mst_lid_stream *stream,
					const struct drm_dp_mst_atomic_payload *payload)
{
	return payload && !payload->delete && !payload->dsc_enabled &&
		!stream->state->fec && !stream->state->dsc_aux &&
		stream->pbn[MSM_DP_MST_RAW] > 0 && stream->bpp[MSM_DP_MST_RAW] > 0 &&
		payload->pbn == stream->pbn[MSM_DP_MST_RAW] &&
		stream->state->bpp == (unsigned int)stream->bpp[MSM_DP_MST_RAW];
}

static int msm_dp_mst_lid_keep_raw_companion(struct msm_dp_mst *mst,
					     struct drm_atomic_commit *state,
					     u32 changing_crtcs)
{
	struct msm_dp_mst_lid_stream streams[2] = {};
	struct msm_dp_mst_lid_budget budget = {};
	struct drm_dp_mst_topology_state *topology;
	struct drm_connector_state *conn_state;
	struct drm_connector *conn;
	unsigned int count = 0, modesets = 0, index;
	int i, ret;

	if (hweight32(changing_crtcs) != 1)
		return 0;

	for_each_new_connector_in_state(state, conn, conn_state, i) {
		struct drm_crtc_state *old_crtc, *new_crtc;
		struct msm_dp_mst_lid_stream *stream;

		if (!conn_state->crtc || conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		if (count == ARRAY_SIZE(streams))
			return 0;
		old_crtc = drm_atomic_get_old_crtc_state(state, conn_state->crtc);
		new_crtc = drm_atomic_get_new_crtc_state(state, conn_state->crtc);
		if (!old_crtc || !new_crtc || !old_crtc->active || !new_crtc->active ||
		    new_crtc->connectors_changed || to_mst_state(conn_state)->fec ||
		    to_mst_state(conn_state)->dsc_aux)
			return 0;

		stream = &streams[count++];
		stream->conn = to_dp_mst_connector(conn);
		stream->state = to_mst_state(conn_state);
		stream->mode = &new_crtc->mode;
		stream->modeset = changing_crtcs & drm_crtc_mask(conn_state->crtc);
		modesets += stream->modeset;
	}
	if (count != ARRAY_SIZE(streams) || modesets != 1)
		return 0;

	topology = drm_atomic_get_mst_topology_state(state, &mst->mst_mgr);
	if (IS_ERR(topology))
		return PTR_ERR(topology);

	budget.pbn_div = drm_dp_get_vc_payload_bw(READ_ONCE(mst->link->link_caps.rate),
						READ_ONCE(mst->link->link_caps.num_lanes));
	if (!budget.pbn_div.full || budget.pbn_div.full != topology->pbn_div.full)
		return 0;
	budget.slots = topology->total_avail_slots;
	ret = msm_dp_mst_lid_snapshot_budget(&mst->mst_mgr, topology, streams, count, &budget);
	if (ret)
		return 0;

	for (index = 0; index < count; index++) {
		struct msm_dp_mst_lid_stream *stream = &streams[index];
		struct drm_dp_mst_atomic_payload *payload;

		msm_dp_mst_lid_raw_format(stream, &mst->link->link_caps, false);
		if (stream->modeset)
			continue;
		payload = drm_atomic_get_mst_payload_state(topology, stream->conn->mst_port);
		if (!msm_dp_mst_lid_raw_matches(stream, payload))
			return 0;
	}

	return msm_dp_mst_lid_plan_fits(streams, count, 0, &budget);
}

static int msm_dp_mst_lid_apply(struct msm_dp_mst *mst, struct drm_atomic_commit *commit,
				struct drm_dp_mst_topology_state *topology,
				struct msm_dp_mst_lid_stream *streams,
				unsigned int count, unsigned int mask, u8 fec)
{
	struct drm_dp_mst_port *failing_port;
	unsigned int i;
	int ret;

	for (i = 0; i < count; i++) {
		enum msm_dp_mst_lid_format format = msm_dp_mst_lid_format(mask, i);
		struct drm_dp_mst_port *port = streams[i].conn->mst_port;
		struct drm_dp_mst_atomic_payload *payload;

		if (!streams[i].modeset) {
			payload = drm_atomic_get_mst_payload_state(topology, port);
			/*
			 * Mode helpers have now produced the adjusted modes. An
			 * unchanged bridge may only retain its exact raw payload.
			 */
			if (mask || !msm_dp_mst_lid_raw_matches(&streams[i], payload))
				return -EINVAL;
			continue;
		}

		ret = drm_dp_atomic_find_time_slots(commit, &mst->mst_mgr, port,
						    streams[i].pbn[format]);
		if (ret < 0)
			return ret;
		payload = drm_atomic_get_mst_payload_state(topology, port);
		if (WARN_ON_ONCE(!payload))
			return -EINVAL;
		payload->dsc_enabled = format == MSM_DP_MST_DSC;
	}

	ret = drm_dp_mst_atomic_check_mgr(commit, &mst->mst_mgr, topology, &failing_port);
	if (ret)
		return ret;

	for (i = 0; i < count; i++) {
		enum msm_dp_mst_lid_format format = msm_dp_mst_lid_format(mask, i);
		struct msm_dp_mst_connector_state *state = streams[i].state;

		if (!streams[i].modeset)
			continue;
		state->bpp = streams[i].bpp[format];
		state->fec = mask ? fec : 0;
		if (format == MSM_DP_MST_DSC) {
			state->dsc = streams[i].dsc;
			state->dsc_aux = streams[i].aux;
		} else {
			memset(&state->dsc, 0, sizeof(state->dsc));
			state->dsc_aux = NULL;
		}
	}
	return 0;
}

int msm_dp_mst_allocate_lid_payloads(struct msm_dp *dp, struct drm_atomic_commit *state,
				     unsigned int mixer_width, unsigned int dsc_count,
				     unsigned int dsi_dsc_count)
{
	struct msm_dp_mst_lid_stream streams[2] = {};
	struct drm_dp_mst_topology_state *topology;
	struct drm_connector_state *conn_state;
	struct drm_connector *conn;
	struct msm_dp_mst *mst;
	struct msm_dp_mst_lid_budget budget = {};
	unsigned int count = 0, stream_index;
	bool changed = false;
	int i, mask = 0, ret;
	u8 fec = 0;

	if (!dp || !dp->mst_lid_policy || !READ_ONCE(dp->mst_active))
		return 0;
	mst = dp->msm_dp_mst;

	for_each_new_connector_in_state(state, conn, conn_state, i) {
		struct drm_crtc_state *crtc_state;
		struct msm_dp_mst_lid_stream *stream;

		if (!conn_state->crtc || conn->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(conn)->dp_mst != mst)
			continue;
		crtc_state = drm_atomic_get_new_crtc_state(state, conn_state->crtc);
		if (!crtc_state)
			continue;
		changed |= crtc_state->mode_changed || crtc_state->connectors_changed;
		if (count == ARRAY_SIZE(streams))
			return -ENOSPC;
		stream = &streams[count++];
		stream->conn = to_dp_mst_connector(conn);
		stream->state = to_mst_state(conn_state);
		stream->mode = &crtc_state->adjusted_mode;
		stream->modeset = drm_atomic_crtc_needs_modeset(crtc_state);
	}
	if (!changed || !count)
		return 0;

	budget.pbn_div = drm_dp_get_vc_payload_bw(READ_ONCE(mst->link->link_caps.rate),
						READ_ONCE(mst->link->link_caps.num_lanes));
	if (!budget.pbn_div.full)
		return -ENOLINK;
	topology = drm_atomic_get_mst_topology_state(state, &mst->mst_mgr);
	if (IS_ERR(topology))
		return PTR_ERR(topology);

	budget.slots = topology->total_avail_slots;
	ret = msm_dp_mst_lid_snapshot_budget(&mst->mst_mgr, topology, streams, count, &budget);
	if (ret)
		return ret;

	for (stream_index = 0; stream_index < count; stream_index++)
		msm_dp_mst_lid_raw_format(&streams[stream_index], &mst->link->link_caps, false);
	if (msm_dp_mst_lid_plan_fits(streams, count, 0, &budget))
		goto apply;

	fec = READ_ONCE(dp->mst_fec_cap);
	if (!fec)
		return -ENOSPC;

	ret = msm_dp_mst_dsc_budget(state, dsc_count, dsi_dsc_count);
	if (ret < 0)
		return ret;
	if (!ret)
		return -ENOSPC;
	budget.blocks = ret;

	for (stream_index = 0; stream_index < count; stream_index++) {
		struct msm_dp_mst_lid_stream *stream = &streams[stream_index];

		msm_dp_mst_lid_raw_format(stream, &mst->link->link_caps, true);
		stream->pbn[MSM_DP_MST_DSC] = msm_dp_mst_prepare_dsc(stream->conn, stream->mode, false,
								    &stream->dsc, &stream->aux);
		stream->bpp[MSM_DP_MST_DSC] = 24;
		stream->blocks = stream->mode->hdisplay > mixer_width ? 2 : 1;
	}

	mask = msm_dp_mst_lid_select_dsc(streams, count, &budget);
	if (mask < 0)
		return mask;
	if (READ_ONCE(dp_mst_dsc_adaptive_bpp))
		msm_dp_mst_lid_upgrade_dsc(streams, count, mask, &budget);

apply:
	topology->pbn_div = budget.pbn_div;
	return msm_dp_mst_lid_apply(mst, state, topology, streams, count, mask, fec);
}

int msm_dp_mst_attach_encoder(struct msm_dp *dp_display, unsigned int stream_id,
			      struct drm_encoder *encoder)
{
	struct msm_dp_mst *mst = dp_display->msm_dp_mst;
	struct msm_dp_panel *dp_panel;

	if (stream_id >= mst->max_streams || mst->mst_encoders[stream_id].enc)
		return -EINVAL;
	dp_panel = msm_dp_display_get_panel(dp_display, stream_id);
	if (!dp_panel) {
		drm_err(dp_display->drm_dev,
			"[MST] failed to allocate panel for stream %d\n", stream_id);
		return -ENOMEM;
	}

	mst->mst_encoders[stream_id].enc = encoder;
	mst->mst_encoders[stream_id].stream_id = stream_id;
	mst->mst_encoders[stream_id].dp_panel = dp_panel;

	return 0;
}

int msm_dp_mst_display_set_mgr_state(struct msm_dp *dp_display, bool state)
{
	struct msm_dp_mst *mst = dp_display->msm_dp_mst;
	int rc;

	rc = drm_dp_mst_topology_mgr_set_mst(&mst->mst_mgr, state);
	if (rc < 0) {
		drm_err(dp_display->drm_dev,
			"[MST] failed to set topology mgr state to %d rc:%d\n", state, rc);
	}

	drm_dbg_kms(dp_display->drm_dev, "[MST] set_mgr_state state:%d\n", state);
	return rc;
}

void msm_dp_mst_display_hpd_irq(struct msm_dp *dp_display)
{
	int rc;
	struct msm_dp_mst *mst = dp_display->msm_dp_mst;
	unsigned int esi_res = DP_SINK_COUNT_ESI + 1;
	int i;

	guard(mutex)(&mst->hpd_irq_lock);

	for (i = 0; i < MSM_DP_MST_HPD_IRQ_MAX_TRIES; i++) {
		u8 ack[8] = {};
		u8 esi[4];
		bool handled;

		rc = drm_dp_dpcd_read_data(mst->dp_aux, DP_SINK_COUNT_ESI, esi, 4);
		if (rc < 0) {
			DRM_ERROR("DPCD sink status read failed, rlen=%d\n", rc);
			return;
		}

		rc = drm_dp_mst_hpd_irq_handle_event(&mst->mst_mgr, esi, ack, &handled);
		if (!handled)
			break;

		rc = drm_dp_dpcd_write_byte(mst->dp_aux, esi_res, ack[1]);
		if (rc < 0) {
			DRM_ERROR("DPCD esi_res failed. rc=%d\n", rc);
			return;
		}

		drm_dp_mst_hpd_irq_send_new_request(&mst->mst_mgr);
	}
}

static struct drm_encoder *
msm_dp_mst_atomic_best_encoder(struct drm_connector *connector, struct drm_atomic_commit *state)
{
	struct msm_dp_mst_connector *mst_conn = to_dp_mst_connector(connector);
	struct msm_dp_mst *mst = mst_conn->dp_mst;
	struct drm_connector_state *conn_state;
	struct drm_connector *iter;
	struct drm_connector_list_iter conn_iter;
	u32 stream_mask = 0;
	u32 pending_before = 0;
	u32 i;

	conn_state = drm_atomic_get_new_connector_state(state, connector);
	if (!conn_state || !conn_state->crtc)
		return NULL;

	if (conn_state->best_encoder)
		return conn_state->best_encoder;

	drm_connector_list_iter_begin(connector->dev, &conn_iter);
	drm_for_each_connector_iter(iter, &conn_iter) {
		struct drm_connector_state *peer_state;
		int stream_id;

		if (iter == connector ||
		    iter->funcs != &msm_dp_drm_mst_connector_funcs ||
		    to_dp_mst_connector(iter)->dp_mst != mst)
			continue;

		peer_state = drm_atomic_get_new_connector_state(state, iter) ?: iter->state;
		if (!peer_state || !peer_state->crtc)
			continue;

		/* The DRM conflict prepass has not set best_encoder yet. */
		if (!peer_state->best_encoder) {
			if (drm_connector_index(iter) < drm_connector_index(connector))
				pending_before++;
			continue;
		}

		stream_id = msm_dp_mst_encoder_stream_id(mst, peer_state->best_encoder);
		if (stream_id >= 0 && stream_id < mst->max_streams)
			stream_mask |= BIT(stream_id);
	}
	drm_connector_list_iter_end(&conn_iter);

	for (i = 0; i < mst->max_streams; i++) {
		if ((stream_mask & BIT(i)) || !mst->mst_encoders[i].enc)
			continue;
		if (pending_before) {
			pending_before--;
			continue;
		}
		return mst->mst_encoders[i].enc;
	}

	return NULL;
}

/* DRM MST callbacks */
static const struct drm_connector_helper_funcs msm_dp_drm_mst_connector_helper_funcs = {
	.get_modes =    msm_dp_mst_connector_get_modes,
	.detect_ctx =   msm_dp_mst_connector_detect,
	.mode_valid =   msm_dp_mst_connector_mode_valid,
	.atomic_best_encoder = msm_dp_mst_atomic_best_encoder,
	.atomic_check = msm_dp_mst_connector_atomic_check,
};

void msm_dp_mst_report_link_failure(struct msm_dp *dp_display, bool notify)
{
	struct msm_dp_mst *mst = dp_display->msm_dp_mst;
	struct drm_connector_list_iter iter;
	struct drm_connector *connector;

	if (!mst)
		return;
	drm_connector_list_iter_begin(dp_display->drm_dev, &iter);
	drm_for_each_connector_iter(connector, &iter)
		if (connector->funcs == &msm_dp_drm_mst_connector_funcs &&
		    to_dp_mst_connector(connector)->dp_mst == mst)
			drm_connector_set_link_status_property(connector, DRM_MODE_LINK_STATUS_BAD);
	drm_connector_list_iter_end(&iter);
	if (notify)
		drm_kms_helper_hotplug_event(dp_display->drm_dev);
}

static struct drm_connector *
msm_dp_mst_add_connector(struct drm_dp_mst_topology_mgr *mgr,
			 struct drm_dp_mst_port *port, const char *pathprop)
{
	struct msm_dp_mst *mst = container_of(mgr, struct msm_dp_mst, mst_mgr);
	struct drm_device *dev = mst->msm_dp->drm_dev;
	struct msm_dp_mst_connector *mst_conn;
	struct drm_connector *connector;
	int rc, i;

	mst_conn = kzalloc_obj(*mst_conn);
	if (!mst_conn)
		return NULL;

	connector = &mst_conn->connector;
	rc = drm_connector_dynamic_init(dev, connector,
					&msm_dp_drm_mst_connector_funcs,
					DRM_MODE_CONNECTOR_DisplayPort, NULL);
	if (rc)
		goto err_free;

	mst_conn->dp_mst = mst;

	drm_connector_helper_add(connector, &msm_dp_drm_mst_connector_helper_funcs);
	connector->funcs->reset(connector);
	if (!connector->state) {
		rc = -ENOMEM;
		goto err_connector;
	}
	connector->max_bpc_property = mst->max_bpc_property;
	drm_object_attach_property(&connector->base, mst->max_bpc_property, 8);
	connector->state->max_requested_bpc = 8;
	connector->state->max_bpc = 8;

	/* add all encoders as possible encoders */
	for (i = 0; i < mst->max_streams; i++) {
		rc = drm_connector_attach_encoder(connector, mst->mst_encoders[i].enc);
		if (rc) {
			drm_err(dev, "[MST] failed to attach encoder:%u to conn:%d rc:%d\n",
				mst->mst_encoders[i].enc->base.id,
				connector->base.id, rc);
			goto err_connector;
		}
	}

	mst_conn->mst_port = port;
	drm_dp_mst_get_port_malloc(port);

	drm_object_attach_property(&connector->base,
				   dev->mode_config.path_property, 0);
	drm_object_attach_property(&connector->base,
				   dev->mode_config.tile_property, 0);
	drm_connector_set_path_property(connector, pathprop);

	drm_dbg_kms(dev, "[MST] add_connector done conn:%d max_streams:%u\n",
		    connector->base.id, mst->max_streams);

	return connector;

err_connector:
	drm_connector_cleanup(connector);
err_free:
	kfree(mst_conn);
	return NULL;
}

static void msm_dp_mst_poll_hpd_irq(struct drm_dp_mst_topology_mgr *mgr)
{
	struct msm_dp_mst *mst = container_of(mgr, struct msm_dp_mst, mst_mgr);

	msm_dp_mst_display_hpd_irq(mst->msm_dp);
}

static const struct drm_dp_mst_topology_cbs msm_dp_mst_drm_cbs = {
	.add_connector = msm_dp_mst_add_connector,
	.poll_hpd_irq  = msm_dp_mst_poll_hpd_irq,
	.batch_connector_registration = true,
};

int msm_dp_mst_mgr_init(struct msm_dp *dp_display, struct msm_dp_link *link,
			 u32 max_streams, struct drm_dp_aux *drm_aux)
{
	struct drm_device *dev = dp_display->drm_dev;
	struct msm_dp_mst *mst;
	int ret;

	mst = kzalloc_obj(*mst);
	if (!mst)
		return -ENOMEM;

	mst->mst_mgr.cbs = &msm_dp_mst_drm_cbs;
	mst->msm_dp = dp_display;
	mst->link = link;
	mst->max_streams = max_streams;
	mst->dp_aux = drm_aux;

	/* DRM properties are static objects owned by mode_config. */
	mst->max_bpc_property = drm_property_create_range(dev, 0, "max bpc", 8, 10);
	if (!mst->max_bpc_property) {
		kfree(mst);
		return -ENOMEM;
	}

	ret = drm_dp_mst_topology_mgr_init(&mst->mst_mgr, dev,
					   drm_aux,
					   16,
					   max_streams,
					   dp_display->connector->base.id);
	if (ret) {
		drm_err(dev, "[MST] topology manager init failed\n");
		drm_property_destroy(dev, mst->max_bpc_property);
		kfree(mst);
		return ret;
	}

	mutex_init(&mst->mst_lock);
	mutex_init(&mst->hpd_irq_lock);
	dp_display->msm_dp_mst = mst;
	return 0;
}

void msm_dp_mst_mgr_destroy(struct msm_dp *dp_display)
{
	struct msm_dp_mst *mst = dp_display->msm_dp_mst;
	unsigned int i;

	if (!mst)
		return;

	drm_dp_mst_topology_mgr_destroy(&mst->mst_mgr);
	for (i = 0; i < mst->max_streams; i++)
		msm_dp_panel_put(mst->mst_encoders[i].dp_panel);
	mutex_destroy(&mst->hpd_irq_lock);
	mutex_destroy(&mst->mst_lock);
	dp_display->msm_dp_mst = NULL;
	kfree(mst);
}
