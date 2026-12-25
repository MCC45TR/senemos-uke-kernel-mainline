// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2014 Red Hat
 * Author: Rob Clark <robdclark@gmail.com>
 */

#include <linux/iopoll.h>
#include <drm/display/drm_dp_mst_helper.h>
#include <drm/drm_atomic_uapi.h>
#include <drm/drm_blend.h>
#include <drm/drm_self_refresh_helper.h>
#include <drm/drm_vblank.h>

#include "msm_atomic_trace.h"
#include "msm_drv.h"
#include "msm_gem.h"
#include "msm_kms.h"
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
#include "dsi/dsi.h"
#if IS_ENABLED(CONFIG_DRM_MSM_DPU)
struct msm_display_topology;
#include "disp/dpu1/dpu_encoder.h"
#endif
#endif

/*
 * Helpers to control vblanks while we flush.. basically just to ensure
 * that vblank accounting is switched on, so we get valid seqn/timestamp
 * on pageflip events (if requested)
 */

static void vblank_get(struct msm_kms *kms, unsigned crtc_mask)
{
	struct drm_crtc *crtc;

	for_each_crtc_mask(kms->dev, crtc, crtc_mask) {
		if (!crtc->state->active)
			continue;
		drm_crtc_vblank_get(crtc);
	}
}

static void vblank_put(struct msm_kms *kms, unsigned crtc_mask)
{
	struct drm_crtc *crtc;

	for_each_crtc_mask(kms->dev, crtc, crtc_mask) {
		if (!crtc->state->active)
			continue;
		drm_crtc_vblank_put(crtc);
	}
}

static void lock_crtcs(struct msm_kms *kms, unsigned int crtc_mask)
{
	int crtc_index;
	struct drm_crtc *crtc;

	for_each_crtc_mask(kms->dev, crtc, crtc_mask) {
		crtc_index = drm_crtc_index(crtc);
		mutex_lock_nested(&kms->commit_lock[crtc_index], crtc_index);
	}
}

static void unlock_crtcs(struct msm_kms *kms, unsigned int crtc_mask)
{
	struct drm_crtc *crtc;

	for_each_crtc_mask_reverse(kms->dev, crtc, crtc_mask)
		mutex_unlock(&kms->commit_lock[drm_crtc_index(crtc)]);
}

static void msm_atomic_async_commit(struct msm_kms *kms, int crtc_idx)
{
	unsigned crtc_mask = BIT(crtc_idx);

	trace_msm_atomic_async_commit_start(crtc_mask);

	lock_crtcs(kms, crtc_mask);

	if (!(kms->pending_crtc_mask & crtc_mask)) {
		unlock_crtcs(kms, crtc_mask);
		goto out;
	}

	kms->pending_crtc_mask &= ~crtc_mask;

	kms->funcs->enable_commit(kms);

	vblank_get(kms, crtc_mask);

	/*
	 * Flush hardware updates:
	 */
	trace_msm_atomic_flush_commit(crtc_mask);
	kms->funcs->flush_commit(kms, crtc_mask);

	/*
	 * Wait for flush to complete:
	 */
	trace_msm_atomic_wait_flush_start(crtc_mask);
	kms->funcs->wait_flush(kms, crtc_mask);
	trace_msm_atomic_wait_flush_finish(crtc_mask);
	if (kms->funcs->retire_flush)
		kms->funcs->retire_flush(kms, crtc_mask);

	vblank_put(kms, crtc_mask);

	kms->funcs->complete_commit(kms, crtc_mask);
	unlock_crtcs(kms, crtc_mask);
	kms->funcs->disable_commit(kms);

out:
	trace_msm_atomic_async_commit_finish(crtc_mask);
}

static void msm_atomic_pending_work(struct kthread_work *work)
{
	struct msm_pending_timer *timer = container_of(work,
			struct msm_pending_timer, work.work);

	msm_atomic_async_commit(timer->kms, timer->crtc_idx);
}

int msm_atomic_init_pending_timer(struct msm_pending_timer *timer,
		struct msm_kms *kms, int crtc_idx)
{
	timer->kms = kms;
	timer->crtc_idx = crtc_idx;

	timer->worker = kthread_run_worker(0, "atomic-worker-%d", crtc_idx);
	if (IS_ERR(timer->worker)) {
		int ret = PTR_ERR(timer->worker);
		timer->worker = NULL;
		return ret;
	}
	sched_set_fifo(timer->worker->task);

	msm_hrtimer_work_init(&timer->work, timer->worker,
			      msm_atomic_pending_work,
			      CLOCK_MONOTONIC, HRTIMER_MODE_ABS);

	return 0;
}

void msm_atomic_destroy_pending_timer(struct msm_pending_timer *timer)
{
	if (timer->worker) {
		hrtimer_cancel(&timer->work.timer);
		kthread_destroy_worker(timer->worker);
	}
	timer->worker = NULL;
}

static bool can_do_async(struct drm_atomic_commit *state,
		struct drm_crtc **async_crtc)
{
	struct drm_connector_state *connector_state;
	struct drm_connector *connector;
	struct drm_crtc_state *crtc_state;
	struct drm_crtc *crtc;
	int i, num_crtcs = 0;

	if (!(state->legacy_cursor_update || state->async_update))
		return false;

	/* any connector change, means slow path: */
	for_each_new_connector_in_state(state, connector, connector_state, i)
		return false;

	for_each_new_crtc_in_state(state, crtc, crtc_state, i) {
		if (drm_atomic_crtc_needs_modeset(crtc_state))
			return false;
		if (!crtc_state->active)
			return false;
		if (++num_crtcs > 1)
			return false;
		*async_crtc = crtc;
	}

	return true;
}

/* Get bitmask of crtcs that will need to be flushed.  The bitmask
 * can be used with for_each_crtc_mask() iterator, to iterate
 * effected crtcs without needing to preserve the atomic state.
 */
static unsigned get_crtc_mask(struct drm_atomic_commit *state)
{
	struct drm_crtc_state *crtc_state;
	struct drm_crtc *crtc;
	unsigned i, mask = 0;

	for_each_new_crtc_in_state(state, crtc, crtc_state, i)
		mask |= drm_crtc_mask(crtc);

	return mask;
}

/* Exact fixed-link Uke OEM updates retain panel power, RESX and touch RAM. */
static bool msm_uke_dfps_failed(void)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	return msm_dsi_manager_uke_dfps_failed();
#else
	return false;
#endif
}

#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
static bool msm_uke_abm_changed(struct drm_atomic_commit *state, struct drm_crtc *crtc)
{
	struct drm_connector_state *old, *new;
	struct drm_connector *connector;
	int i;

	for_each_oldnew_connector_in_state(state, connector, old, new, i)
		if (connector->abm_level_property && old->crtc == crtc &&
		    new->crtc == crtc && old->abm_level != new->abm_level)
			return true;
	return false;
}
#endif

static void msm_uke_abm_commit(struct drm_atomic_commit *state)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	struct drm_connector_state *old, *new;
	struct drm_crtc_state *crtc_state;
	struct drm_connector *connector;
	struct drm_encoder *encoder;
	int i, ret;

	for_each_oldnew_connector_in_state(state, connector, old, new, i) {
		if (!connector->abm_level_property || old->abm_level == new->abm_level ||
		    !new->crtc || old->crtc != new->crtc)
			continue;
		crtc_state = drm_atomic_get_new_crtc_state(state, new->crtc);
		/* The ordinary full modeset applies ABM in panel prepare. */
		if (!crtc_state || !crtc_state->active || drm_atomic_crtc_needs_modeset(crtc_state))
			continue;
		drm_for_each_encoder_mask(encoder, state->dev, crtc_state->encoder_mask) {
			ret = msm_dsi_manager_uke_abm_apply(encoder, new->abm_level);
			if (ret)
				drm_err_ratelimited(state->dev, "Uke atomic ABM update failed: %d\n", ret);
		}
	}
#endif
}

static unsigned int msm_uke_dfps_prepare(struct msm_kms *kms,
					struct drm_atomic_commit *state)
{
	unsigned int mask = 0;
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	struct drm_crtc_state *old, *new;
	struct drm_crtc *crtc;
	struct drm_encoder *enc;
	int i;

	for_each_oldnew_crtc_in_state(state, crtc, old, new, i) {
		/* A combined timing/ABM transaction takes the proven full modeset. */
		if (msm_uke_abm_changed(state, crtc))
			continue;
		if (!old->active || !new->active || !new->mode_changed ||
		    (!old->vrr_enabled && new->vrr_enabled) ||
		    new->active_changed || new->connectors_changed ||
		    new->color_mgmt_changed || old->encoder_mask != new->encoder_mask ||
		    hweight32(new->encoder_mask) != 1)
			continue;
		drm_for_each_encoder_mask(enc, state->dev, new->encoder_mask) {
			bool prepared;

			if (old->vrr_enabled) {
#if IS_ENABLED(CONFIG_DRM_MSM_DPU)
				if (!dpu_encoder_uke_avr_active(enc))
					continue;
#else
				continue;
#endif
			}
			if (kms->funcs->prepare_dfps)
				prepared = kms->funcs->prepare_dfps(kms, state, old, new, enc);
			else
				prepared = msm_dsi_manager_uke_dfps_prepare(enc, &old->adjusted_mode,
									  &new->adjusted_mode);
			if (prepared)
				mask |= drm_crtc_mask(crtc);
		}
	}
#endif
	return mask;
}

static void msm_mask_modeset(struct drm_atomic_commit *state, unsigned int mask,
			      bool hide)
{
	struct drm_crtc_state *new;
	struct drm_crtc *crtc;
	int i;

	for_each_new_crtc_in_state(state, crtc, new, i) {
		if (mask & drm_crtc_mask(crtc))
			new->mode_changed = !hide;
	}
}

static unsigned int msm_keep_scanout_mask(struct msm_kms *kms,
					 struct drm_atomic_commit *state)
{
	struct drm_crtc_state *old, *new;
	struct drm_crtc *crtc;
	unsigned int mask = 0;
	int i;

	if (!kms->funcs->keep_scanout)
		return 0;

	for_each_oldnew_crtc_in_state(state, crtc, old, new, i) {
		if (new->mode_changed && !msm_uke_abm_changed(state, crtc) &&
		    kms->funcs->keep_scanout(kms, state, old, new))
			mask |= drm_crtc_mask(crtc);
	}

	return mask;
}

static int msm_uke_dfps_wait_active(struct drm_encoder *encoder,
				    const struct drm_display_mode *mode)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI) && IS_ENABLED(CONFIG_DRM_MSM_DPU)
	int line;
	int start = mode->vtotal - mode->vsync_start + mode->vsync_end - mode->vsync_start;
	int end = mode->vdisplay + start - mode->vdisplay / 4;

	/* OEM active window, bounded by two frames of the slowest exact mode. */
	return read_poll_timeout(dpu_encoder_get_linecount, line,
				 line > start && line < end, 100, 70000, false, encoder);
#else
	return -EOPNOTSUPP;
#endif
}

static int msm_uke_dfps_panel(struct drm_atomic_commit *state, unsigned int mask,
			      bool before)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	struct drm_connector_state *conn_state;
	struct drm_connector *connector;
	struct drm_connector_list_iter iter;
	int ret = 0;

	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		struct drm_crtc_state *old, *new;
		struct drm_encoder *enc;
		struct drm_crtc *crtc;
		u64 sequence;

		conn_state = drm_atomic_get_new_connector_state(state, connector);
		if (!conn_state)
			conn_state = connector->state;
		crtc = conn_state->crtc;
		if (!crtc || !(mask & drm_crtc_mask(crtc)))
			continue;
		old = drm_atomic_get_old_crtc_state(state, crtc);
		new = drm_atomic_get_new_crtc_state(state, crtc);
		enc = conn_state->best_encoder;
		if (before) {
			ret = msm_uke_dfps_wait_active(enc, &old->adjusted_mode);
			if (ret)
				break;
		}
		ret = msm_dsi_manager_uke_dfps_panel(enc, &old->adjusted_mode,
						     &new->adjusted_mode, before);
		if (ret)
			break;
		if (!before || drm_mode_vrefresh(&old->adjusted_mode) != 60 ||
		    drm_mode_vrefresh(&new->adjusted_mode) == 120)
			continue;
		/* Exact O82 PEN_CLEAR precedes a real frame and active scan. */
		sequence = drm_crtc_vblank_count(crtc);
		drm_crtc_wait_one_vblank(crtc);
		if (drm_crtc_vblank_count(crtc) == sequence) {
			ret = -ETIMEDOUT;
			break;
		}
		ret = msm_uke_dfps_wait_active(enc, &old->adjusted_mode);
		if (ret)
			break;
	}
	drm_connector_list_iter_end(&iter);
	return ret;
#else
	return -EOPNOTSUPP;
#endif
}

static int msm_uke_dfps_modeset(struct drm_atomic_commit *state, unsigned int mask)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	struct drm_connector_state *conn_state;
	struct drm_connector *connector;
	struct drm_connector_list_iter iter;

	drm_connector_list_iter_begin(state->dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		const struct drm_encoder_helper_funcs *funcs;
		struct drm_crtc_state *new;
		struct drm_encoder *enc;

		conn_state = drm_atomic_get_new_connector_state(state, connector);
		if (!conn_state)
			conn_state = connector->state;
		if (!conn_state->crtc || !(mask & drm_crtc_mask(conn_state->crtc)))
			continue;
		new = drm_atomic_get_new_crtc_state(state, conn_state->crtc);
		enc = conn_state->best_encoder;
		funcs = enc->helper_private;
		if (funcs && funcs->atomic_mode_set)
			funcs->atomic_mode_set(enc, new, conn_state);
#if IS_ENABLED(CONFIG_DRM_MSM_DPU)
		/* OEM timing setup also retimes AVR before the common INTF flush. */
		if (dpu_encoder_uke_avr_retime(enc, new)) {
			drm_connector_list_iter_end(&iter);
			return -EIO;
		}
#endif
	}
	drm_connector_list_iter_end(&iter);
	return msm_dsi_manager_uke_dfps_stage();
#else
	return -EOPNOTSUPP;
#endif
}

static void msm_uke_dfps_complete(struct drm_atomic_commit *state, unsigned int mask)
{
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
	struct drm_crtc *crtc;

	for_each_crtc_mask(state->dev, crtc, mask) {
		u64 sequence = drm_crtc_vblank_count(crtc);

		drm_crtc_wait_one_vblank(crtc);
		if (drm_crtc_vblank_count(crtc) == sequence)
			goto failed;
	}
	if (!msm_dsi_manager_uke_dfps_complete())
		return;
failed:
	msm_dsi_manager_uke_dfps_fail();
	drm_err(state->dev, "Uke DFPS latch unproved; reboot required\n");
#endif
}

static int msm_atomic_check_with_resources(struct drm_device *dev,
					   struct drm_atomic_commit *state,
					   struct msm_kms *kms)
{
	int ret;

	ret = drm_atomic_helper_check_modeset(dev, state);
	if (ret)
		return ret;

	ret = kms->funcs->prepare_resources(kms, state);
	if (ret)
		return ret;

	if (dev->mode_config.normalize_zpos) {
		ret = drm_atomic_normalize_zpos(dev, state);
		if (ret)
			return ret;
	}

	ret = drm_atomic_helper_check_planes(dev, state);
	if (ret)
		return ret;

	if (state->legacy_cursor_update)
		state->async_update = !drm_atomic_helper_async_check(dev, state);
	drm_self_refresh_helper_alter_state(state);

	return 0;
}

int msm_atomic_check(struct drm_device *dev, struct drm_atomic_commit *state)
{
	struct msm_drm_private *priv = dev->dev_private;
	struct msm_kms *kms = priv->kms;
	int ret = 0;

	if (msm_uke_dfps_failed())
		return -EIO;

	if (kms && kms->funcs && kms->funcs->check_mode_changed)
		ret = kms->funcs->check_mode_changed(kms, state);
	if (ret)
		return ret;

	if (kms && kms->funcs && kms->funcs->prepare_resources)
		ret = msm_atomic_check_with_resources(dev, state, kms);
	else
		ret = drm_atomic_helper_check(dev, state);
	if (ret)
		return ret;

	if (kms && kms->funcs && kms->funcs->check_resources) {
		ret = kms->funcs->check_resources(kms, state);
		if (ret)
			return ret;
	}

	return drm_dp_mst_atomic_check(state);
}

int msm_atomic_commit_setup(struct drm_atomic_commit *state)
{
	return drm_dp_mst_atomic_setup_commit(state);
}

void msm_atomic_commit_tail(struct drm_atomic_commit *state)
{
	struct drm_device *dev = state->dev;
	struct msm_drm_private *priv = dev->dev_private;
	struct msm_kms *kms = priv->kms;
	struct drm_crtc *async_crtc = NULL;
	unsigned crtc_mask = get_crtc_mask(state);
	bool async = can_do_async(state, &async_crtc);
	unsigned int dfps_mask, preserve_mask;

	trace_msm_atomic_commit_tail_start(async, crtc_mask);

	drm_dp_mst_atomic_wait_for_dependencies(state);

	kms->funcs->enable_commit(kms);

	/*
	 * Ensure any previous (potentially async) commit has
	 * completed:
	 */
	lock_crtcs(kms, crtc_mask);
	if (msm_uke_dfps_failed())
		goto quarantined;
	if (kms->funcs->prepare_retire)
		kms->funcs->prepare_retire(kms, state);
	trace_msm_atomic_wait_flush_start(crtc_mask);
	kms->funcs->wait_flush(kms, crtc_mask);
	trace_msm_atomic_wait_flush_finish(crtc_mask);
	if (kms->funcs->commit_failed && kms->funcs->commit_failed(kms, state, true))
		goto quarantined;

	atomic_set(&kms->fault_snapshot_capture, 0);

	/*
	 * Now that there is no in-progress flush, prepare the
	 * current update:
	 */
	if (kms->funcs->prepare_commit)
		kms->funcs->prepare_commit(kms, state);

	/*
	 * Push atomic updates down to hardware:
	 */
	dfps_mask = msm_uke_dfps_prepare(kms, state);
	preserve_mask = dfps_mask | msm_keep_scanout_mask(kms, state);
	if (dfps_mask && msm_uke_dfps_panel(state, dfps_mask, true)) {
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
		msm_dsi_manager_uke_dfps_fail();
#endif
		drm_err(dev, "Uke DFPS pre-kickoff failed; reboot required\n");
		goto quarantined;
	}
	msm_mask_modeset(state, preserve_mask, true);
	drm_atomic_helper_commit_modeset_disables(dev, state);
	msm_mask_modeset(state, preserve_mask, false);
	if (kms->funcs->commit_failed && kms->funcs->commit_failed(kms, state, false))
		goto quarantined;
	drm_atomic_helper_commit_planes(dev, state, 0);
	/* atomic_begin clears CTL flush bits: update INTF timing after planes. */
	if (dfps_mask && msm_uke_dfps_modeset(state, dfps_mask)) {
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
		msm_dsi_manager_uke_dfps_fail();
#endif
		drm_err(dev, "Uke DFPS staging failed; reboot required\n");
		goto quarantined;
	}
	msm_mask_modeset(state, preserve_mask, true);
	drm_atomic_helper_commit_modeset_enables(dev, state);
	msm_mask_modeset(state, preserve_mask, false);
	msm_uke_abm_commit(state);

	if (async) {
		struct msm_pending_timer *timer =
			&kms->pending_timers[drm_crtc_index(async_crtc)];

		/* async updates are limited to single-crtc updates: */
		WARN_ON(crtc_mask != drm_crtc_mask(async_crtc));

		/*
		 * Start timer if we don't already have an update pending
		 * on this crtc:
		 */
		if (!(kms->pending_crtc_mask & crtc_mask)) {
			ktime_t vsync_time, wakeup_time;

			kms->pending_crtc_mask |= crtc_mask;

			if (drm_crtc_next_vblank_start(async_crtc, &vsync_time))
				goto fallback;

			wakeup_time = ktime_sub(vsync_time, ms_to_ktime(1));

			msm_hrtimer_queue_work(&timer->work, wakeup_time,
					HRTIMER_MODE_ABS);
		}

		kms->funcs->disable_commit(kms);
		unlock_crtcs(kms, crtc_mask);
		/*
		 * At this point, from drm core's perspective, we
		 * are done with the atomic update, so we can just
		 * go ahead and signal that it is done:
		 */
		drm_atomic_helper_commit_hw_done(state);
		if (kms->funcs->cleanup_planes)
			kms->funcs->cleanup_planes(kms, state);
		else
			drm_atomic_helper_cleanup_planes(dev, state);

		trace_msm_atomic_commit_tail_finish(async, crtc_mask);

		return;
	}

fallback:
	/*
	 * If there is any async flush pending on updated crtcs, fold
	 * them into the current flush.
	 */
	kms->pending_crtc_mask &= ~crtc_mask;

	vblank_get(kms, crtc_mask);

	/*
	 * Flush hardware updates:
	 */
	trace_msm_atomic_flush_commit(crtc_mask);
	kms->funcs->flush_commit(kms, crtc_mask);
	/* OEM O82 sends the target TP scan group after kickoff with DB held. */
	if (dfps_mask && msm_uke_dfps_panel(state, dfps_mask, false)) {
#if IS_ENABLED(CONFIG_DRM_MSM_DSI)
		msm_dsi_manager_uke_dfps_fail();
#endif
		drm_err(dev, "Uke DFPS post-kickoff failed; reboot required\n");
		vblank_put(kms, crtc_mask);
		goto quarantined;
	}
	/* Retirement proof must remain ordered with the next hardware update. */
	if (!dfps_mask && !kms->funcs->retire_flush)
		unlock_crtcs(kms, crtc_mask);
	/*
	 * Wait for flush to complete:
	 */
	trace_msm_atomic_wait_flush_start(crtc_mask);
	kms->funcs->wait_flush(kms, crtc_mask);
	trace_msm_atomic_wait_flush_finish(crtc_mask);

	if (dfps_mask) {
		msm_uke_dfps_complete(state, dfps_mask);
		if (msm_uke_dfps_failed()) {
			vblank_put(kms, crtc_mask);
			goto quarantined;
		}
	}
	if (kms->funcs->retire_flush)
		kms->funcs->retire_flush(kms, crtc_mask);
	if (dfps_mask || kms->funcs->retire_flush)
		unlock_crtcs(kms, crtc_mask);
	vblank_put(kms, crtc_mask);

	lock_crtcs(kms, crtc_mask);
	kms->funcs->complete_commit(kms, crtc_mask);
	unlock_crtcs(kms, crtc_mask);
	kms->funcs->disable_commit(kms);

	drm_atomic_helper_commit_hw_done(state);
	if (kms->funcs->cleanup_planes)
		kms->funcs->cleanup_planes(kms, state);
	else
		drm_atomic_helper_cleanup_planes(dev, state);

	trace_msm_atomic_commit_tail_finish(async, crtc_mask);
	return;

quarantined:
	unlock_crtcs(kms, crtc_mask);
	kms->funcs->disable_commit(kms);
	drm_atomic_helper_commit_hw_done(state);
	/* Unproved completion: retain old scanout and prepared pins until reboot. */
	drm_atomic_commit_get(state);
	trace_msm_atomic_commit_tail_finish(async, crtc_mask);
}
