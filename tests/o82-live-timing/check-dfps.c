// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define CONFIG_DRM_MSM_DSI 1
#define CONFIG_DRM_MSM_DPU 1
#define IS_ENABLED(option) (option)
#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define hweight32(v) __builtin_popcount(v)
#define DRM_MODE_CONNECTOR_DSI 16

struct drm_display_mode { int hdisplay, vdisplay, rate; };
struct drm_crtc { struct { unsigned int id; } base; unsigned int index; };
struct drm_encoder { unsigned int index; };
struct drm_connector { int connector_type; };
struct drm_connector_state {
	struct drm_crtc *crtc;
	struct drm_encoder *best_encoder;
	void *hdr_output_metadata;
	int colorspace, max_requested_bpc;
};
struct drm_crtc_state {
	struct drm_crtc *crtc;
	struct drm_display_mode mode, adjusted_mode;
	unsigned int encoder_mask, connector_mask, plane_mask;
	bool enable, active, planes_changed, self_refresh_active, active_changed;
	bool connectors_changed, color_mgmt_changed, vrr_enabled, mode_changed;
};
struct dpu_crtc_state {
	struct drm_crtc_state base;
	int num_mixers;
	bool o82_native_color, o82_bt2020, o82_pq, cliffs_dest_scaler, keep_scanout;
};
struct drm_private_state { int unused; };
struct dpu_global_state {
	struct drm_private_state base;
	unsigned int mixer_to_crtc_id[4], ctl_to_crtc_id[4], pingpong_to_crtc_id[4];
	unsigned int dspp_to_crtc_id[4], dsc_to_crtc_id[4], cwb_to_crtc_id[4], cdm_to_crtc_id;
};
struct drm_device {
	struct drm_encoder *encoder;
};
struct drm_atomic_commit {
	struct drm_device *dev;
	bool async_update, abm_changed;
	unsigned int crtc_count, conn_count;
	struct drm_crtc_state *old_crtcs[2], *new_crtcs[2];
	struct drm_connector *connectors[2];
	struct drm_connector_state *old_conns[2], *new_conns[2];
	struct dpu_global_state *old_global, *new_global;
};
struct msm_kms;
struct msm_kms_funcs {
	bool (*prepare_dfps)(struct msm_kms *, struct drm_atomic_commit *,
			     const struct drm_crtc_state *, struct drm_crtc_state *,
			     struct drm_encoder *);
};
struct msm_kms { const struct msm_kms_funcs *funcs; };
struct dpu_kms { struct msm_kms base; void *catalog; int global_state; };

static int dpu_sm7675_cfg;
static bool o82_live_render_size = true;
static bool board = true, bonded_running = true, supported_pair = true, avr_running = true;
static unsigned int queued;

static bool is_uke(const char *name)
{
	assert(strcmp(name, "xiaomi,uke") == 0);
	return board;
}

#define of_machine_is_compatible(name) is_uke(name)
#define to_dpu_kms(kms) ((struct dpu_kms *)(kms))
#define to_dpu_crtc_state(state) ((struct dpu_crtc_state *)(state))
#define to_dpu_global_state(state) ((struct dpu_global_state *)(state))
#define drm_crtc_mask(crtc) BIT((crtc)->index)
#define drm_atomic_crtc_needs_modeset(crtc_state) ((crtc_state)->mode_changed)
#define drm_dbg_kms(...) ((void)0)
#define drm_atomic_get_old_private_obj_state(commit, obj) \
	((void)(obj), (commit)->old_global ? &(commit)->old_global->base : NULL)
#define drm_atomic_get_new_private_obj_state(commit, obj) \
	((void)(obj), (commit)->new_global ? &(commit)->new_global->base : NULL)
#define msm_uke_abm_changed(commit, target) ((commit)->abm_changed)
#define for_each_new_crtc_in_state(commit, out, new, i) \
	for ((i) = 0; (i) < (int)(commit)->crtc_count && \
	     ((new) = (commit)->new_crtcs[i], (out) = (new)->crtc, true); (i)++)
#define for_each_oldnew_crtc_in_state(commit, out, old, new, i) \
	for ((i) = 0; (i) < (int)(commit)->crtc_count && \
	     ((old) = (commit)->old_crtcs[i], (new) = (commit)->new_crtcs[i], \
	      (out) = (new)->crtc, true); (i)++)
#define for_each_oldnew_connector_in_state(commit, connector, old, new, i) \
	for ((i) = 0; (i) < (int)(commit)->conn_count && \
	     ((connector) = (commit)->connectors[i], (old) = (commit)->old_conns[i], \
	      (new) = (commit)->new_conns[i], true); (i)++)
#define drm_for_each_encoder_mask(enc, dev, mask) \
	for ((enc) = (dev)->encoder; (enc) && ((mask) & BIT((enc)->index)); (enc) = NULL)

static bool qcom_uke_o82_same_scanout_render_change(const struct drm_display_mode *old,
						   const struct drm_display_mode *new,
						   const struct drm_display_mode *old_scanout,
						   const struct drm_display_mode *new_scanout)
{
	return old->hdisplay != new->hdisplay &&
	       old_scanout->hdisplay == new_scanout->hdisplay &&
	       old_scanout->vdisplay == new_scanout->vdisplay &&
	       old_scanout->rate == new_scanout->rate;
}

static bool msm_dsi_manager_uke_keep_video(struct drm_encoder *encoder)
{
	assert(encoder);
	return bonded_running;
}

static bool dpu_encoder_uke_avr_active(struct drm_encoder *encoder)
{
	assert(encoder);
	return avr_running;
}

static bool msm_dsi_manager_uke_dfps_prepare(struct drm_encoder *encoder,
					    const struct drm_display_mode *old,
					    const struct drm_display_mode *new)
{
	assert(encoder);
	if (!bonded_running || !supported_pair || old->rate == new->rate)
		return false;
	queued++;
	return true;
}

#include "actual-dpu.inc"
#include "actual-msm.inc"

#ifndef BASELINE
static const struct msm_kms_funcs dpu_funcs = { .prepare_dfps = dpu_kms_prepare_dfps };
#endif
static const struct msm_kms_funcs legacy_funcs;

int main(void)
{
	struct drm_crtc crtc = { .base.id = 10 }, other = { .base.id = 11, .index = 1 };
	struct drm_encoder encoder = {0};
	struct drm_device device = { .encoder = &encoder };
	struct drm_connector connector = { .connector_type = DRM_MODE_CONNECTOR_DSI };
	struct drm_connector_state before = { .crtc = &crtc, .best_encoder = &encoder,
					      .max_requested_bpc = 10 };
	struct drm_connector_state after = before;
	struct dpu_global_state old_global = { .dspp_to_crtc_id = { 10, 10 } };
	struct dpu_global_state new_global = old_global;
	struct dpu_crtc_state old = {
		.base = {
			.crtc = &crtc, .encoder_mask = BIT(0), .connector_mask = BIT(0),
			.plane_mask = BIT(3), .enable = true, .active = true,
			.mode = { 3200, 2136, 144 }, .adjusted_mode = { 3200, 2136, 144 },
		},
		.num_mixers = 2, .o82_native_color = true,
	};
	struct dpu_crtc_state new = old;
	struct drm_crtc_state other_state = { .crtc = &other };
	struct drm_atomic_commit commit = {
		.dev = &device, .crtc_count = 1, .conn_count = 1,
		.old_crtcs = { &old.base, &other_state },
		.new_crtcs = { &new.base, &other_state },
		.connectors = { &connector }, .old_conns = { &before }, .new_conns = { &after },
		.old_global = &old_global, .new_global = &new_global,
	};
	struct dpu_kms kms = { .base.funcs = &legacy_funcs, .catalog = &dpu_sm7675_cfg };

	new.base.mode_changed = true;
	new.base.mode.rate = new.base.adjusted_mode.rate = 120;
#ifdef BASELINE
	assert(!dpu_kms_keep_scanout(&kms.base, &commit, &old.base, &new.base));
	assert(msm_uke_dfps_prepare(&commit) == BIT(0));
	assert(!new.keep_scanout && queued == 1);
	after.hdr_output_metadata = &commit;
	assert(msm_uke_dfps_prepare(&commit) == BIT(0));
	assert(!new.keep_scanout && queued == 2);
	puts("Original DFPS queues refresh with the colour path still active, even on a metadata change.");
#else
	struct drm_encoder different = { .index = 1 };

	kms.base.funcs = &dpu_funcs;
	assert(msm_uke_dfps_prepare(&kms.base, &commit) == BIT(0));
	assert(new.keep_scanout && queued == 1);
	new.keep_scanout = false;
	assert(!dpu_kms_keep_scanout(&kms.base, &commit, &old.base, &new.base));

#define EXPECT_REJECT(field, value) do { \
	__typeof__(field) saved = (field); \
	(field) = (value); \
	assert(!msm_uke_dfps_prepare(&kms.base, &commit)); \
	assert(!new.keep_scanout && queued == 1); \
	(field) = saved; \
} while (0)
	EXPECT_REJECT(after.hdr_output_metadata, &commit);
	EXPECT_REJECT(after.colorspace, 1);
	EXPECT_REJECT(after.max_requested_bpc, 8);
	EXPECT_REJECT(after.best_encoder, &different);
	EXPECT_REJECT(new.o82_pq, true);
	EXPECT_REJECT(new.o82_native_color, false);
	EXPECT_REJECT(new.base.color_mgmt_changed, true);
	EXPECT_REJECT(new.base.mode.hdisplay, 2400);
	EXPECT_REJECT(new.cliffs_dest_scaler, true);
	EXPECT_REJECT(new_global.dspp_to_crtc_id[1], 11);
	EXPECT_REJECT(new_global.cwb_to_crtc_id[3], 10);
	EXPECT_REJECT(new.base.self_refresh_active, true);
	EXPECT_REJECT(commit.async_update, true);
	EXPECT_REJECT(commit.conn_count, 0);
	EXPECT_REJECT(commit.new_global, NULL);
	EXPECT_REJECT(commit.abm_changed, true);
	EXPECT_REJECT(board, false);
	EXPECT_REJECT(bonded_running, false);
	EXPECT_REJECT(supported_pair, false);
	EXPECT_REJECT(new.base.vrr_enabled, true);
	commit.crtc_count = 2;
	EXPECT_REJECT(other_state.mode_changed, true);
	commit.crtc_count = 1;
	old.base.vrr_enabled = true;
	EXPECT_REJECT(avr_running, false);
	old.base.vrr_enabled = false;

	new.base.mode.rate = new.base.adjusted_mode.rate = 144;
	new.base.mode.hdisplay = 1200;
	new.base.mode.vdisplay = 801;
	new.base.planes_changed = true;
	assert(dpu_kms_keep_scanout(&kms.base, &commit, &old.base, &new.base));
	assert(new.keep_scanout && queued == 1);
	new.keep_scanout = false;
	after.max_requested_bpc = 8;
	assert(!dpu_kms_keep_scanout(&kms.base, &commit, &old.base, &new.base));
	assert(!new.keep_scanout);
	after.max_requested_bpc = 10;

	/* Generic fallback without a DPU callback keeps its existing behavior. */
	kms.base.funcs = &legacy_funcs;
	new.base.mode = old.base.mode;
	new.base.mode.rate = new.base.adjusted_mode.rate = 120;
	assert(msm_uke_dfps_prepare(&kms.base, &commit) == BIT(0));
	assert(!new.keep_scanout && queued == 2);
	puts("O82 144-to-120 Hz, 22 rejected transitions, retained resize and generic fallback passed.");
#endif
}
