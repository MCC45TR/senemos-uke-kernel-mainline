// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2016-2018, The Linux Foundation. All rights reserved.
 */

#define pr_fmt(fmt)	"[drm:%s:%d] " fmt, __func__, __LINE__

#include <linux/cleanup.h>
#include <linux/debugfs.h>
#include <linux/errno.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pm_opp.h>
#include <linux/sort.h>
#include <linux/clk.h>
#include <linux/bitmap.h>
#include <drm/drm_atomic_helper.h>

#include "dpu_kms.h"
#include "dpu_trace.h"
#include "dpu_crtc.h"
#include "dpu_core_perf.h"
#include "dpu_plane.h"

/**
 * enum dpu_perf_mode - performance tuning mode
 * @DPU_PERF_MODE_NORMAL: performance controlled by user mode client
 * @DPU_PERF_MODE_MINIMUM: performance bounded by minimum setting
 * @DPU_PERF_MODE_FIXED: performance bounded by fixed setting
 * @DPU_PERF_MODE_MAX: maximum value, used for error checking
 */
enum dpu_perf_mode {
	DPU_PERF_MODE_NORMAL,
	DPU_PERF_MODE_MINIMUM,
	DPU_PERF_MODE_FIXED,
	DPU_PERF_MODE_MAX
};

/**
 * dpu_core_perf_adjusted_mode_clk - Adjust given mode clock rate according to
 *   the perf clock factor.
 * @mode_clk_rate: unadjusted mode clock rate
 * @perf_cfg: performance configuration
 */
u64 dpu_core_perf_adjusted_mode_clk(u64 mode_clk_rate,
				    const struct dpu_perf_cfg *perf_cfg)
{
	u32 clk_factor;

	clk_factor = perf_cfg->clk_inefficiency_factor;
	if (clk_factor) {
		mode_clk_rate *= clk_factor;
		do_div(mode_clk_rate, 100);
	}

	return mode_clk_rate;
}

static struct dpu_kms *_dpu_crtc_get_kms(struct drm_crtc *crtc)
{
	struct msm_drm_private *priv;
	priv = crtc->dev->dev_private;
	return to_dpu_kms(priv->kms);
}

static void _dpu_core_perf_calc_crtc(const struct dpu_core_perf *core_perf,
				     struct drm_crtc *crtc,
				     struct drm_crtc_state *state,
				     struct dpu_core_perf_params *perf)
{
	const struct dpu_perf_cfg *perf_cfg = core_perf->perf_cfg;
	const struct drm_plane_state *plane_state;
	const struct drm_display_mode *mode;
	struct drm_plane *plane;
	u64 mode_clk;

	if (!perf_cfg || !crtc || !state || !perf) {
		DPU_ERROR("invalid parameters\n");
		return;
	}

	mode = &state->adjusted_mode;
	mode_clk = (u64)mode->vtotal * mode->hdisplay * drm_mode_vrefresh(mode);
	perf->bw_ctl = 0;

	drm_atomic_crtc_state_for_each_plane_state(plane, plane_state, state) {
		u64 plane_bw, plane_clk;

		if (!plane_state->visible)
			continue;

		dpu_plane_calc_perf(plane_state, mode, &plane_bw, &plane_clk);
		perf->bw_ctl += plane_bw;
		mode_clk = max(mode_clk, plane_clk);
	}

	if (perf_cfg->bw_inefficiency_factor) {
		perf->bw_ctl *= perf_cfg->bw_inefficiency_factor;
		do_div(perf->bw_ctl, 100);
	}

	perf->max_per_pipe_ib = perf_cfg->min_dram_ib;
	perf->core_clk_rate = dpu_core_perf_adjusted_mode_clk(mode_clk, perf_cfg);
	DRM_DEBUG_ATOMIC(
		"crtc=%d clk_rate=%llu core_ib=%u core_ab=%u\n",
			crtc->base.id, perf->core_clk_rate,
			perf->max_per_pipe_ib,
			(u32)DIV_ROUND_UP_ULL(perf->bw_ctl, 1000));
}

static unsigned int dpu_core_perf_aggregate(struct drm_device *ddev,
					    enum dpu_crtc_client_type curr_client_type,
					    struct dpu_core_perf_params *perf)
{
	struct drm_crtc *tmp_crtc;
	unsigned int active_crtcs = 0;

	drm_for_each_crtc(tmp_crtc, ddev) {
		const struct dpu_core_perf_params *vote = &to_dpu_crtc(tmp_crtc)->cur_perf;

		if (curr_client_type != dpu_crtc_get_client_type(tmp_crtc))
			continue;

		/* Atomic state can change before the previous scanout stops. */
		perf->max_per_pipe_ib = max(perf->max_per_pipe_ib, vote->max_per_pipe_ib);
		perf->bw_ctl += vote->bw_ctl;
		active_crtcs += !!vote->bw_ctl;
	}

	return active_crtcs;
}

void dpu_core_perf_crtc_calc(struct drm_crtc_state *state)
{
	struct dpu_kms *kms = _dpu_crtc_get_kms(state->crtc);

	_dpu_core_perf_calc_crtc(&kms->perf, state->crtc, state,
				 &to_dpu_crtc_state(state)->new_perf);
}

int dpu_core_perf_atomic_check(struct msm_kms *msm_kms,
			       struct drm_atomic_commit *state)
{
	struct dpu_kms *kms = to_dpu_kms(msm_kms);
	struct drm_crtc_state *old_state, *new_state;
	struct dpu_global_state *global_state = NULL;
	struct drm_crtc *crtc;
	u32 threshold = kms->perf.perf_cfg->max_bw_high;
	u64 bandwidth = 0;
	unsigned int i;

	for_each_oldnew_crtc_in_state(state, crtc, old_state, new_state, i) {
		u64 old_bw = to_dpu_crtc_state(old_state)->new_perf.bw_ctl;
		u64 new_bw = to_dpu_crtc_state(new_state)->new_perf.bw_ctl;

		if (old_bw == new_bw || dpu_crtc_get_client_type(crtc) == NRT_CLIENT)
			continue;

		if (!global_state) {
			global_state = dpu_kms_get_global_state(state);
			if (IS_ERR(global_state))
				return PTR_ERR(global_state);
		}
		global_state->crtc_bw[drm_crtc_index(crtc)] = new_bw;
	}

	if (!global_state)
		return 0;

	/*
	 * The private state serializes reservations with other CRTC commits.
	 * TEST_ONLY and failed commits never publish the updated reservations.
	 */
	for (i = 0; i < ARRAY_SIZE(global_state->crtc_bw); i++)
		bandwidth += global_state->crtc_bw[i];
	bandwidth = DIV_ROUND_UP_ULL(bandwidth, 1000);

	if (bandwidth > threshold) {
		DRM_DEBUG_ATOMIC("requested DPU bandwidth %llu kB/s exceeds %u kB/s\n",
				 bandwidth, threshold);
		return -E2BIG;
	}

	return 0;
}

static int _dpu_core_perf_crtc_update_bus(struct dpu_kms *kms,
					  struct drm_crtc *crtc)
{
	struct dpu_core_perf_params perf = { 0 };
	unsigned int active_crtcs;
	u32 peak_avg_bw;
	int i, ret;
	u32 avg_bw;
	u32 peak_bw;

	lockdep_assert_held(&kms->perf.vote_lock);
	if (!kms->num_paths)
		return 0;

	if (kms->perf.perf_tune.mode == DPU_PERF_MODE_MINIMUM) {
		avg_bw = 0;
		peak_bw = 0;
	} else if (kms->perf.perf_tune.mode == DPU_PERF_MODE_FIXED) {
		avg_bw = kms->perf.fix_core_ab_vote;
		peak_bw = kms->perf.fix_core_ib_vote;
	} else {
		active_crtcs = dpu_core_perf_aggregate(crtc->dev,
				dpu_crtc_get_client_type(crtc), &perf);

		avg_bw = div_u64(perf.bw_ctl, 1000); /*Bps_to_icc*/
		peak_bw = perf.max_per_pipe_ib;

		/*
		 * Uke uses one MDP-to-EBI path for both displays. The OEM
		 * SDE derives the peak from four DDR channels at 64%
		 * efficiency. Keep the platform floor and bandwidth limit.
		 */
		if (active_crtcs > 1 && kms->num_paths == 1 &&
		    of_machine_is_compatible("xiaomi,uke") &&
		    of_device_is_compatible(kms->pdev->dev.of_node,
						    "qcom,sm7675-dpu")) {
			peak_avg_bw = min(avg_bw, kms->perf.perf_cfg->max_bw_high);
			peak_bw = max_t(u32, peak_bw, DIV_ROUND_UP_ULL(
						    (u64)peak_avg_bw * 100, 4 * 64));
		}
	}

	avg_bw /= kms->num_paths;

	for (i = 0; i < kms->num_paths; i++) {
		ret = icc_set_bw(kms->path[i], avg_bw, peak_bw);
		if (ret)
			return ret;
	}

	return 0;
}

/**
 * dpu_core_perf_crtc_release_bw() - request zero bandwidth
 * @crtc: pointer to a crtc
 *
 * Function checks a state variable for the crtc, if all pending commit
 * requests are done, meaning no more bandwidth is needed, release
 * bandwidth request.
 */
void dpu_core_perf_crtc_release_bw(struct drm_crtc *crtc)
{
	struct dpu_crtc *dpu_crtc;
	struct dpu_kms *kms;
	u64 previous_bw;

	if (!crtc) {
		DPU_ERROR("invalid crtc\n");
		return;
	}

	kms = _dpu_crtc_get_kms(crtc);
	dpu_crtc = to_dpu_crtc(crtc);
	guard(mutex)(&kms->perf.vote_lock);

	if (atomic_dec_return(&kms->bandwidth_ref) > 0)
		return;

	/* Release the bandwidth */
	if (kms->perf.enable_bw_release && dpu_crtc->cur_perf.bw_ctl) {
		trace_dpu_cmd_release_bw(crtc->base.id);
		DRM_DEBUG_ATOMIC("Release BW crtc=%d\n", crtc->base.id);
		previous_bw = dpu_crtc->cur_perf.bw_ctl;
		dpu_crtc->cur_perf.bw_ctl = 0;
		if (_dpu_core_perf_crtc_update_bus(kms, crtc)) {
			dpu_crtc->cur_perf.bw_ctl = previous_bw;
			_dpu_core_perf_crtc_update_bus(kms, crtc);
			DPU_ERROR("crtc-%d: failed to release bus bw vote\n", crtc->base.id);
		}
	}
}

static bool dpu_core_perf_update_bw_vote(struct dpu_core_perf_params *vote,
					const struct dpu_core_perf_params *requested,
					bool prepare)
{
	u64 avg = prepare ? max(vote->bw_ctl, requested->bw_ctl) :
			    min(vote->bw_ctl, requested->bw_ctl);
	u32 peak = prepare ? max(vote->max_per_pipe_ib, requested->max_per_pipe_ib) :
			     min(vote->max_per_pipe_ib, requested->max_per_pipe_ib);

	if (avg == vote->bw_ctl && peak == vote->max_per_pipe_ib)
		return false;

	vote->bw_ctl = avg;
	vote->max_per_pipe_ib = peak;
	return true;
}

static u64 _dpu_core_perf_get_core_clk_rate(struct dpu_kms *kms)
{
	u64 clk_rate;
	struct drm_crtc *crtc;
	struct dpu_crtc_state *dpu_cstate;

	if (kms->perf.perf_tune.mode == DPU_PERF_MODE_FIXED)
		return kms->perf.fix_core_clk_rate;

	if (kms->perf.perf_tune.mode == DPU_PERF_MODE_MINIMUM)
		return kms->perf.max_core_clk_rate;

	clk_rate = 0;
	drm_for_each_crtc(crtc, kms->dev) {
		if (crtc->enabled) {
			dpu_cstate = to_dpu_crtc_state(crtc->state);
			clk_rate = max(dpu_cstate->new_perf.core_clk_rate,
							clk_rate);
		}
	}

	return clk_rate;
}

/**
 * dpu_core_perf_crtc_update - update performance of the given crtc
 * @crtc: Pointer to crtc
 * @params_changed: true if crtc parameters are modified
 * return: zero if success, or error code otherwise
 */
int dpu_core_perf_crtc_update(struct drm_crtc *crtc,
			      int params_changed)
{
	struct dpu_core_perf_params *new, *old, previous;
	bool update_bus = false, update_clk = false;
	u64 clk_rate = 0;
	struct dpu_crtc *dpu_crtc;
	struct dpu_crtc_state *dpu_cstate;
	struct dpu_kms *kms;
	int ret;

	if (!crtc) {
		DPU_ERROR("invalid crtc\n");
		return -EINVAL;
	}

	kms = _dpu_crtc_get_kms(crtc);
	guard(mutex)(&kms->perf.vote_lock);

	dpu_crtc = to_dpu_crtc(crtc);
	dpu_cstate = to_dpu_crtc_state(crtc->state);

	DRM_DEBUG_ATOMIC("crtc:%d enabled:%d core_clk:%llu\n",
			crtc->base.id, crtc->enabled, kms->perf.core_clk_rate);

	old = &dpu_crtc->cur_perf;
	new = &dpu_cstate->new_perf;
	previous = *old;

	if (crtc->enabled) {
		/* Raise each vote before kickoff and lower it after completion. */
		update_bus = dpu_core_perf_update_bw_vote(old, new, params_changed);

		if ((params_changed && new->core_clk_rate > old->core_clk_rate) ||
		    (!params_changed && new->core_clk_rate < old->core_clk_rate)) {
			old->core_clk_rate = new->core_clk_rate;
			update_clk = true;
		}
	} else {
		DRM_DEBUG_ATOMIC("crtc=%d disable\n", crtc->base.id);
		update_bus = old->bw_ctl || old->max_per_pipe_ib;
		update_clk = old->core_clk_rate != 0;
		memset(old, 0, sizeof(*old));
	}

	trace_dpu_perf_crtc_update(crtc->base.id, new->bw_ctl,
		new->core_clk_rate, !crtc->enabled, update_bus, update_clk);

	if (update_bus) {
		ret = _dpu_core_perf_crtc_update_bus(kms, crtc);
		if (ret) {
			*old = previous;
			_dpu_core_perf_crtc_update_bus(kms, crtc);
			DPU_ERROR("crtc-%d: failed to update bus bw vote\n",
				  crtc->base.id);
			return ret;
		}
	}

	/*
	 * Update the clock after bandwidth vote to ensure
	 * bandwidth is available before clock rate is increased.
	 */
	if (update_clk) {
		clk_rate = _dpu_core_perf_get_core_clk_rate(kms);

		DRM_DEBUG_ATOMIC("clk:%llu\n", clk_rate);

		trace_dpu_core_perf_update_clk(kms->dev, !crtc->enabled, clk_rate);

		/* If we're going offline, PM callbacks will disable the clocks instead */
		if (!clk_rate)
			return 0;

		clk_rate = min(clk_rate, kms->perf.max_core_clk_rate);
		ret = dev_pm_opp_set_rate(&kms->pdev->dev, clk_rate);
		if (ret) {
			DPU_ERROR("failed to set core clock rate %llu\n", clk_rate);
			return ret;
		}

		kms->perf.core_clk_rate = clk_rate;
		DRM_DEBUG_ATOMIC("update clk rate = %lld HZ\n", clk_rate);
	}
	return 0;
}

#ifdef CONFIG_DEBUG_FS

static ssize_t _dpu_core_perf_mode_write(struct file *file,
		    const char __user *user_buf, size_t count, loff_t *ppos)
{
	struct dpu_core_perf *perf = file->private_data;
	u32 perf_mode = 0;
	int ret;

	ret = kstrtouint_from_user(user_buf, count, 0, &perf_mode);
	if (ret)
		return ret;

	if (perf_mode >= DPU_PERF_MODE_MAX)
		return -EINVAL;

	if (perf_mode == DPU_PERF_MODE_FIXED) {
		DRM_INFO("fix performance mode\n");
	} else if (perf_mode == DPU_PERF_MODE_MINIMUM) {
		/* run the driver with max clk and BW vote */
		DRM_INFO("minimum performance mode\n");
	} else if (perf_mode == DPU_PERF_MODE_NORMAL) {
		/* reset the perf tune params to 0 */
		DRM_INFO("normal performance mode\n");
	}
	perf->perf_tune.mode = perf_mode;

	return count;
}

static ssize_t _dpu_core_perf_mode_read(struct file *file,
			char __user *buff, size_t count, loff_t *ppos)
{
	struct dpu_core_perf *perf = file->private_data;
	int len;
	char buf[128];

	len = scnprintf(buf, sizeof(buf),
			"mode %d\n",
			perf->perf_tune.mode);

	return simple_read_from_buffer(buff, count, ppos, buf, len);
}

static const struct file_operations dpu_core_perf_mode_fops = {
	.open = simple_open,
	.read = _dpu_core_perf_mode_read,
	.write = _dpu_core_perf_mode_write,
};

/**
 * dpu_core_perf_debugfs_init - initialize debugfs for core performance context
 * @dpu_kms: Pointer to the dpu_kms struct
 * @parent: Pointer to parent debugfs
 */
int dpu_core_perf_debugfs_init(struct dpu_kms *dpu_kms, struct dentry *parent)
{
	struct dpu_core_perf *perf = &dpu_kms->perf;
	struct dentry *entry;

	entry = debugfs_create_dir("core_perf", parent);

	debugfs_create_u64("max_core_clk_rate", 0600, entry,
			&perf->max_core_clk_rate);
	debugfs_create_u64("core_clk_rate", 0600, entry,
			&perf->core_clk_rate);
	debugfs_create_u32("enable_bw_release", 0600, entry,
			(u32 *)&perf->enable_bw_release);
	debugfs_create_u32("low_core_ab", 0400, entry,
			(u32 *)&perf->perf_cfg->max_bw_low);
	debugfs_create_u32("max_core_ab", 0400, entry,
			(u32 *)&perf->perf_cfg->max_bw_high);
	debugfs_create_u32("min_core_ib", 0400, entry,
			(u32 *)&perf->perf_cfg->min_core_ib);
	debugfs_create_u32("min_llcc_ib", 0400, entry,
			(u32 *)&perf->perf_cfg->min_llcc_ib);
	debugfs_create_u32("min_dram_ib", 0400, entry,
			(u32 *)&perf->perf_cfg->min_dram_ib);
	debugfs_create_file("perf_mode", 0600, entry,
			(u32 *)perf, &dpu_core_perf_mode_fops);
	debugfs_create_u64("fix_core_clk_rate", 0600, entry,
			&perf->fix_core_clk_rate);
	debugfs_create_u32("fix_core_ib_vote", 0600, entry,
			&perf->fix_core_ib_vote);
	debugfs_create_u32("fix_core_ab_vote", 0600, entry,
			&perf->fix_core_ab_vote);

	return 0;
}
#endif

/**
 * dpu_core_perf_init - initialize the given core performance context
 * @perf: Pointer to core performance context
 * @perf_cfg: Pointer to platform performance configuration
 * @max_core_clk_rate: Maximum core clock rate
 */
int dpu_core_perf_init(struct dpu_core_perf *perf,
		const struct dpu_perf_cfg *perf_cfg,
		unsigned long max_core_clk_rate)
{
	mutex_init(&perf->vote_lock);
	perf->perf_cfg = perf_cfg;
	perf->max_core_clk_rate = max_core_clk_rate;

	return 0;
}
