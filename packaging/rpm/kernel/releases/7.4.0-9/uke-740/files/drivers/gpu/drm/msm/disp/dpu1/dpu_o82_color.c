// SPDX-License-Identifier: GPL-2.0-only
/* Paired Uke postblend ownership through the actual native CRTC path. */
#include <linux/errno.h>
#include <linux/firmware.h>
#include <linux/hdmi.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_color_mgmt.h>
#include <drm/drm_connector.h>
#include <drm/drm_edid.h>
#include <drm/drm_print.h>
#include <drm/drm_property.h>

#include "msm_drv.h"
#include "dpu_crtc.h"
#include "dpu_encoder.h"
#include "dpu_hw_ctl.h"
#include "dpu_hw_dspp.h"
#include "dpu_kms.h"
#include "dpu_o82_color.h"
#include "dpu_o82_power.h"
#include "dpu_o82_profiles.h"
#include "dpu_o82_regdma.h"
#include "uke-o82-hdr-format.h"

/* Empty by default until private-data delivery and physical qualification. */
static char *o82_color_profile;
module_param(o82_color_profile, charp, 0444);
MODULE_PARM_DESC(o82_color_profile,
	"Experimental O82 initial preset; requires matching private firmware; default disabled");

static bool o82_hdr10_trial;
module_param(o82_hdr10_trial, bool, 0444);
MODULE_PARM_DESC(o82_hdr10_trial,
	"Opt in to fitted O82 static HDR10; default disabled");

struct dpu_o82_color {
	struct dpu_o82_profiles profiles;
	/* CPU firmware readers precede the power/transport locks; close drains first. */
	struct mutex lock;
	bool failed;
	bool p3_edid;
	bool hdr10;
	bool hdr_trial_only;
	bool profile_programmed;
};

static struct dpu_kms *o82_kms(struct drm_device *drm)
{
	struct msm_drm_private *priv = drm->dev_private;

	return to_dpu_kms(priv->kms);
}

bool dpu_o82_color_requested(const struct drm_crtc_state *state)
{
	struct drm_encoder *encoder;

	if (!o82_kms(state->crtc->dev)->o82_color)
		return false;
	drm_for_each_encoder_mask(encoder, state->crtc->dev, state->encoder_mask)
		if (encoder->encoder_type == DRM_MODE_ENCODER_DSI)
			return true;
	return false;
}

bool dpu_o82_color_blocked(struct drm_encoder *encoder)
{
	struct dpu_kms *kms = o82_kms(encoder->dev);
	struct dpu_o82_color *color = kms->o82_color;

	return encoder->encoder_type == DRM_MODE_ENCODER_DSI && color &&
		(READ_ONCE(color->failed) || !kms->o82_regdma ||
		 READ_ONCE(kms->o82_regdma->closing));
}

static struct drm_encoder *o82_display_encoder(struct drm_device *dev, u32 mask)
{
	struct drm_encoder *encoder, *panel = NULL;

	drm_for_each_encoder_mask(encoder, dev, mask) {
		/* DPU virtual encoders are writeback routes, without a panel link. */
		if (encoder->encoder_type == DRM_MODE_ENCODER_VIRTUAL)
			continue;
		if (encoder->encoder_type != DRM_MODE_ENCODER_DSI || panel)
			return NULL;
		panel = encoder;
	}

	return panel;
}

struct o82_wire_format {
	bool bt2020;
	bool pq;
};

static int o82_wire_state(const struct drm_connector_state *conn, bool hdr10,
			 struct o82_wire_format *format)
{
	const struct hdr_output_metadata *hdr;

	if (conn->colorspace != DRM_MODE_COLORIMETRY_DEFAULT &&
	    conn->colorspace != DRM_MODE_COLORIMETRY_BT2020_RGB)
		return -EOPNOTSUPP;
	format->bt2020 = conn->colorspace == DRM_MODE_COLORIMETRY_BT2020_RGB;
	format->pq = false;
	if (!conn->hdr_output_metadata)
		return 0;
	if (conn->hdr_output_metadata->length != sizeof(*hdr))
		return -EINVAL;
	hdr = conn->hdr_output_metadata->data;
	if (hdr->metadata_type || hdr->hdmi_metadata_type1.metadata_type)
		return -EOPNOTSUPP;
	if (hdr->hdmi_metadata_type1.eotf == HDMI_EOTF_SMPTE_ST2084) {
		if (!hdr10 || !format->bt2020)
			return -EOPNOTSUPP;
		format->pq = true;
	} else if (hdr->hdmi_metadata_type1.eotf != HDMI_EOTF_TRADITIONAL_GAMMA_SDR) {
		return -EOPNOTSUPP;
	}
	return 0;
}

void dpu_o82_color_mode_changed(struct drm_crtc_state *state)
{
	const struct dpu_o82_color *color;
	struct drm_connector_state *old, *new;
	struct drm_connector *connector;
	int i;

	if (!dpu_o82_color_requested(state))
		return;
	color = o82_kms(state->crtc->dev)->o82_color;
	for_each_oldnew_connector_in_state(state->state, connector, old, new, i) {
		struct o82_wire_format previous, next;

		if (!connector || connector->connector_type != DRM_MODE_CONNECTOR_DSI ||
		    new->crtc != state->crtc)
			continue;
		if (old->colorspace == new->colorspace &&
		    drm_connector_atomic_hdr_metadata_equal(old, new))
			continue;

		/* These fitted tables depend on encoding, independent of mastering metadata. */
		if (o82_wire_state(old, color->hdr10, &previous) ||
		    o82_wire_state(new, color->hdr10, &next) ||
		    previous.bt2020 != next.bt2020 || previous.pq != next.pq)
			state->mode_changed = true;
	}
}

static bool o82_profile_needed(const struct dpu_o82_color *color,
			       const struct dpu_crtc_state *candidate,
			       const struct drm_crtc_state *old)
{
	/* Retain ownership on SDR return and across an inactive CRTC. */
	return !color->hdr_trial_only || candidate->o82_bt2020 ||
		(old && to_dpu_crtc_state(old)->o82_native_color) ||
		READ_ONCE(color->profile_programmed);
}

int dpu_o82_color_check(struct drm_crtc *crtc, struct drm_crtc_state *state)
{
	struct dpu_crtc_state *cstate = to_dpu_crtc_state(state);
	const struct dpu_o82_color *color = o82_kms(crtc->dev)->o82_color;
	const struct drm_crtc_state *old;
	struct drm_connector_state *conn;
	struct drm_connector *connector;
	struct drm_encoder *selected;
	unsigned int i, mask = 0;
	int ret;

	cstate->o82_native_color = false;
	if (!dpu_o82_color_requested(state) || !state->enable ||
	    !drm_atomic_crtc_effectively_active(state))
		return 0;
	selected = o82_display_encoder(crtc->dev, state->encoder_mask);
	if (!selected)
		return -EOPNOTSUPP;
	if (drm_atomic_crtc_needs_modeset(state)) {
		struct o82_wire_format format;

		connector = drm_atomic_get_new_connector_for_encoder(state->state, selected);
		if (!connector)
			return -EINVAL;
		conn = drm_atomic_get_new_connector_state(state->state, connector);
		if (!conn || conn->crtc != crtc)
			return -EINVAL;
		ret = o82_wire_state(conn, color->hdr10, &format);
		if (ret)
			return ret;
		cstate->o82_bt2020 = format.bt2020;
		cstate->o82_pq = format.pq;
	}
	old = drm_atomic_get_old_crtc_state(state->state, crtc);
	if (!o82_profile_needed(color, cstate, old))
		return 0;
	if (cstate->num_mixers != 2 || cstate->num_ctls != 1 ||
	    !cstate->hw_ctls[0] || !cstate->hw_ctls[0]->ops.update_pending_flush_dspp)
		return -EOPNOTSUPP;
	if (dpu_o82_color_blocked(selected))
		return -EIO;
	if (state->gamma_lut &&
	    state->gamma_lut->length != 1024 * sizeof(struct drm_color_lut))
		return -EINVAL;
	for (i = 0; i < 2; i++) {
		struct dpu_crtc_mixer *mixer = &cstate->mixers[i];
		unsigned int bit;

		if (!mixer->hw_dspp || mixer->lm_ctl != cstate->hw_ctls[0] ||
		    mixer->hw_dspp->idx < DSPP_0 || mixer->hw_dspp->idx > DSPP_2)
			return -EINVAL;
		bit = BIT(mixer->hw_dspp->idx - DSPP_0);
		if (mask & bit)
			return -EINVAL;
		mask |= bit;
	}

	cstate->o82_native_color = true;
	return 0;
}

static unsigned int o82_gc_value(const struct drm_crtc_state *state,
				const u8 *factory, unsigned int i, unsigned int channel)
{
	const struct dpu_crtc_state *cstate = to_dpu_crtc_state(state);
	const struct drm_color_lut *lut;
	unsigned int value = o82_hdr_u16(factory + 6 * i + 2 * channel);

	if (dpu_crtc_o82_balance_active(cstate)) {
		if (channel == 0)
			return dpu_crtc_o82_attenuate(value, cstate->o82_balance & U16_MAX);
		if (channel == 2)
			return dpu_crtc_o82_attenuate(value, cstate->o82_balance >> 16);
	}
	if (!state->gamma_lut)
		return value;
	lut = state->gamma_lut->data;
	return drm_color_lut_extract(channel == 0 ? lut[value].red :
				     channel == 1 ? lut[value].green : lut[value].blue, 10);
}

int dpu_o82_color_gc(struct drm_crtc *crtc, struct dpu_hw_gc_lut *gc)
{
	static const unsigned int channels[] = { 1, 2, 0 };
	const struct dpu_crtc_state *state = to_dpu_crtc_state(crtc->state);
	struct dpu_o82_color_input input;
	struct dpu_o82_color *color = o82_kms(crtc->dev)->o82_color;
	u32 *out[] = { gc->c0, gc->c1, gc->c2 };
	unsigned int i, c;
	int ret;

	mutex_lock(&color->lock);
	if (READ_ONCE(color->failed)) {
		ret = -EIO;
		goto out;
	}
	ret = dpu_o82_profiles_input(&color->profiles,
				     state->o82_bt2020, state->o82_pq, &input);
	if (ret) {
		WRITE_ONCE(color->failed, true);
		goto out;
	}
	memset(gc, 0, sizeof(*gc));
	for (c = 0; c < 3; c++)
		for (i = 0; i < 512; i++)
			out[c][i] = o82_gc_value(crtc->state, input.gc, 2 * i, channels[c]) |
				o82_gc_value(crtc->state, input.gc, 2 * i + 1, channels[c]) << 16;
out:
	mutex_unlock(&color->lock);
	return ret;
}

int dpu_o82_color_commit(struct drm_crtc *crtc)
{
	struct dpu_kms *kms = o82_kms(crtc->dev);
	struct dpu_crtc_state *state = to_dpu_crtc_state(crtc->state);
	struct dpu_o82_color_input input;
	struct drm_encoder *encoder;
	u8 *gc;
	unsigned int i, c, mask = 0;
	int ret;

	if (!state->o82_native_color || !drm_atomic_crtc_needs_modeset(crtc->state))
		return 0;
	mutex_lock(&kms->o82_color->lock);
	if (READ_ONCE(kms->o82_color->failed)) {
		ret = -EIO;
		goto out;
	}
	encoder = o82_display_encoder(crtc->dev, crtc->state->encoder_mask);
	if (!encoder) {
		ret = -EOPNOTSUPP;
		goto fail;
	}
	ret = dpu_encoder_o82_stopped(encoder);
	if (ret)
		goto fail;
	ret = dpu_o82_profiles_input(&kms->o82_color->profiles,
				     state->o82_bt2020, state->o82_pq, &input);
	if (ret)
		goto fail;
	gc = kmalloc(1024 * 3 * 2, GFP_KERNEL);
	if (!gc) {
		ret = -ENOMEM;
		goto fail;
	}
	for (i = 0; i < 1024; i++)
		for (c = 0; c < 3; c++) {
			unsigned int value = o82_gc_value(crtc->state, input.gc, i, c);

			gc[6 * i + 2 * c] = value;
			gc[6 * i + 2 * c + 1] = value >> 8;
		}
	input.gc = gc;
	for (i = 0; i < 2; i++)
		mask |= BIT(state->mixers[i].hw_dspp->idx - DSPP_0);
	ret = dpu_o82_power_upload(kms, state->hw_ctls[0], &input, mask);
	kfree(gc); /* The synchronous encoder copied it into the retained GEM object. */
	if (ret)
		goto fail;
	WRITE_ONCE(kms->o82_color->profile_programmed, true);
	for (i = 0; i < 2; i++) {
		struct dpu_hw_ctl *ctl = state->hw_ctls[0];
		unsigned int id = state->mixers[i].hw_dspp->idx;

		ctl->ops.update_pending_flush_dspp(ctl, id, DPU_DSPP_IGC);
		ctl->ops.update_pending_flush_dspp(ctl, id, DPU_DSPP_GAMUT);
		ctl->ops.update_pending_flush_dspp(ctl, id, DPU_DSPP_GC);
		if (input.pa_managed)
			ctl->ops.update_pending_flush_dspp(ctl, id, DPU_DSPP_PA);
	}
	goto out;
fail:
	WRITE_ONCE(kms->o82_color->failed, true);
	drm_err(crtc->dev, "O82 paired color upload failed: %d\n", ret);
out:
	mutex_unlock(&kms->o82_color->lock);
	return ret;
}

static int o82_color_preflight_error(struct dpu_kms *kms, bool p3_edid,
				    bool hdr10, int error)
{
	if (hdr10) {
		dev_warn(&kms->pdev->dev, "O82 HDR10 unavailable, retaining SDR: %d\n", error);
		return 0;
	}
	if (!p3_edid)
		return error;

	dev_warn(&kms->pdev->dev, "O82 built-in Display P3 unavailable: %d\n", error);
	return 0;
}

int dpu_o82_color_init(struct dpu_kms *kms)
{
	const char *profile = o82_color_profile;
	struct dpu_o82_color *color;
	struct dpu_o82_color_input input;
	struct device_node *node;
	unsigned int panel = 0, count = 0;
	bool p3_edid = false;
	bool hdr10 = o82_hdr10_trial;
	bool explicit_profile = profile && *profile;
	int ret;

	for_each_compatible_node(node, NULL, "xiaomi,o82-36-02-0a")
		if (of_device_is_available(node)) {
			panel = 0x36;
			count++;
			p3_edid |= of_property_read_bool(node, "xiaomi,builtin-p3-edid");
		}
	for_each_compatible_node(node, NULL, "xiaomi,o82-42-02-0b")
		if (of_device_is_available(node)) {
			panel = 0x42;
			count++;
			p3_edid |= of_property_read_bool(node, "xiaomi,builtin-p3-edid");
		}

	if (explicit_profile) {
		/* An explicit legacy preset keeps the existing module semantics. */
		p3_edid = false;
	} else if (p3_edid || hdr10) {
		profile = "standard_P3";
	} else {
		return 0;
	}

	if (!kms->o82_regdma || strnlen(profile, 64) >= 64)
		return o82_color_preflight_error(kms, p3_edid, hdr10, -EINVAL);
	if (count != 1)
		return o82_color_preflight_error(kms, p3_edid, hdr10, -ENODEV);
	color = devm_kzalloc(&kms->pdev->dev, sizeof(*color), GFP_KERNEL);
	if (!color)
		return o82_color_preflight_error(kms, p3_edid, hdr10, -ENOMEM);
	mutex_init(&color->lock);
	ret = dpu_o82_profiles_load(&color->profiles, &kms->pdev->dev, panel);
	if (ret)
		goto free_color;
	ret = dpu_o82_profiles_select(&color->profiles, profile);
	if (!ret && p3_edid) {
		ret = dpu_o82_profiles_input(&color->profiles, 0, 0, &input);
		if (!ret && input.primaries != O82_COLOR_P3)
			ret = -EINVAL;
	}
	if (!ret && hdr10)
		ret = dpu_o82_profiles_input(&color->profiles, 1, 1, &input);
	if (ret) {
		dpu_o82_profiles_unload(&color->profiles);
		goto free_color;
	}
	color->p3_edid = p3_edid;
	color->hdr10 = hdr10;
	color->hdr_trial_only = hdr10 && !explicit_profile && !p3_edid;
	kms->o82_color = color;
	return 0;

free_color:
	devm_kfree(&kms->pdev->dev, color);
	return o82_color_preflight_error(kms, p3_edid, hdr10, ret);
}

static int o82_fitted_edid_attach(struct dpu_kms *kms, const struct drm_edid *edid,
				  bool hdr10)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *connector, *panel = NULL;
	bool ambiguous = false;
	int ret = -ENODEV;

	drm_connector_list_iter_begin(kms->dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		if (connector->connector_type != DRM_MODE_CONNECTOR_DSI)
			continue;
		if (panel) {
			ambiguous = true;
			break;
		}
		panel = connector;
		drm_connector_get(panel);
	}
	drm_connector_list_iter_end(&iter);
	if (!panel)
		return ret;
	if (!ambiguous) {
		if (hdr10) {
			ret = drm_mode_create_hdmi_colorspace_property(panel,
					BIT(DRM_MODE_COLORIMETRY_BT2020_RGB));
			if (ret)
				goto put;
			ret = drm_connector_attach_colorspace_property(panel);
			if (ret)
				goto put;
		}
		ret = drm_edid_connector_update(panel, edid);
		if (!ret && hdr10)
			drm_connector_attach_hdr_output_metadata_property(panel);
	}
put:
	drm_connector_put(panel);
	return ret;
}

static int o82_color_edid_error(struct dpu_kms *kms, int error)
{
	struct dpu_o82_color *color = kms->o82_color;
	bool hdr10 = color->hdr10;

	if (!color->p3_edid && !hdr10)
		return error;

	/* Connector setup runs before the first native hardware commit. */
	kms->o82_color = NULL;
	dpu_o82_profiles_unload(&color->profiles);
	devm_kfree(&kms->pdev->dev, color);
	return o82_color_preflight_error(kms, true, hdr10, error);
}

int dpu_o82_color_connectors_init(struct dpu_kms *kms)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *connector;
	struct dpu_o82_color *color = kms->o82_color;
	struct dpu_o82_color_input input;
	const struct drm_edid *edid;
	u8 bytes[O82_HDR_EDID_SIZE];
	unsigned int count = 0;
	int ret = 0;

	if (!color)
		return 0;
	ret = dpu_o82_profiles_input(&color->profiles, 0, 0, &input);
	if (ret || !o82_color_make_edid(bytes, input.primaries, color->hdr10))
		return o82_color_edid_error(kms, ret ? ret : -EINVAL);
	edid = drm_edid_alloc(bytes, sizeof(bytes));
	if (!edid)
		return o82_color_edid_error(kms, -ENOMEM);
	if (color->p3_edid || color->hdr10) {
		ret = o82_fitted_edid_attach(kms, edid, color->hdr10);
		drm_edid_free(edid);
		if (ret)
			return o82_color_edid_error(kms, ret);
		if (color->hdr10)
			drm_info(kms->dev, "O82 fitted static HDR10 trial available\n");
		else
			drm_info(kms->dev, "O82 built-in Display P3 D65 EDID available\n");
		return 0;
	}
	drm_connector_list_iter_begin(kms->dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		if (connector->connector_type != DRM_MODE_CONNECTOR_DSI)
			continue;
		count++;
		ret = drm_mode_create_hdmi_colorspace_property(connector,
					BIT(DRM_MODE_COLORIMETRY_BT2020_RGB));
		if (!ret)
			ret = drm_connector_attach_colorspace_property(connector);
		if (!ret)
			ret = drm_edid_connector_update(connector, edid);
		if (ret)
			break;
		drm_connector_attach_hdr_output_metadata_property(connector);
	}
	drm_connector_list_iter_end(&iter);
	drm_edid_free(edid);
	return ret ? ret : count == 1 ? 0 : -ENODEV;
}

void dpu_o82_color_fini(struct dpu_kms *kms)
{
	if (!kms->o82_color)
		return;
	mutex_lock(&kms->o82_color->lock);
	WRITE_ONCE(kms->o82_color->failed, true);
	dpu_o82_profiles_unload(&kms->o82_color->profiles);
	mutex_unlock(&kms->o82_color->lock);
}
