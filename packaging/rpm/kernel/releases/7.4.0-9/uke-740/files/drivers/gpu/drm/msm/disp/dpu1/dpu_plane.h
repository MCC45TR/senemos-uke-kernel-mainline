/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) 2015-2018, The Linux Foundation. All rights reserved.
 * Copyright (C) 2013 Red Hat
 * Author: Rob Clark <robdclark@gmail.com>
 */

#ifndef _DPU_PLANE_H_
#define _DPU_PLANE_H_

#include <drm/drm_crtc.h>

#include "dpu_kms.h"
#include "dpu_hw_mdss.h"
#include "dpu_hw_sspp.h"
#include "dpu_cliffs_rgb.h"

/**
 * struct dpu_plane_state: Define dpu extension of drm plane state object
 * @base:	base drm plane state object
 * @colorop_csc: VIG matrix selected by the DRM color pipeline
 * @colorop_igc: Cliffs VIG transfer LUT selected by the DRM color pipeline
 * @colorop_gamut: Cliffs VIG gamut LUT selected by the DRM color pipeline
 * @pipe:	software pipe description array
 * @pipe_cfg:	software pipe configuration array
 * @stage:	assigned by crtc blender
 * @needs_qos_remap: qos remap settings need to be updated
 * @multirect_index: index of the rectangle of SSPP
 * @multirect_mode: parallel or time multiplex multirect mode
 * @pending:	whether the current update is still pending
 * @needs_dirtyfb: whether attached CRTC needs pixel data explicitly flushed
 * @layout:     framebuffer memory layout
 */
struct dpu_plane_state {
	struct drm_plane_state base;
	const struct dpu_csc_cfg *colorop_csc;
	struct drm_property_blob *colorop_igc;
	struct drm_property_blob *colorop_gamut;
	struct dpu_cliffs_rgb_state rgb_color;
	bool needs_cliffs_rgb;
	struct dpu_sw_pipe pipe[PIPES_PER_PLANE];
	struct dpu_sw_pipe_cfg pipe_cfg[PIPES_PER_PLANE];
	enum dpu_stage stage;
	bool needs_qos_remap;
	bool pending;

	bool needs_dirtyfb;

	struct dpu_hw_fmt_layout layout;
};

#define to_dpu_plane_state(x) \
	container_of(x, struct dpu_plane_state, base)

struct dpu_crtc_state;

void dpu_plane_flush(struct drm_plane *plane, struct drm_atomic_commit *state,
		     const struct dpu_crtc_state *cstate);
void dpu_plane_program_excl_rects(struct drm_crtc *crtc);

void dpu_plane_set_error(struct drm_plane *plane, bool error);

struct drm_plane *dpu_plane_init(struct drm_device *dev,
		uint32_t pipe, enum drm_plane_type type,
		unsigned long possible_crtcs);

struct drm_plane *dpu_plane_init_virtual(struct drm_device *dev,
					 enum drm_plane_type type,
					 unsigned long possible_crtcs);

int dpu_plane_color_fill(struct drm_plane *plane,
		uint32_t color, uint32_t alpha);

#ifdef CONFIG_DEBUG_FS
void dpu_plane_danger_signal_ctrl(struct drm_plane *plane, bool enable);
#else
static inline void dpu_plane_danger_signal_ctrl(struct drm_plane *plane, bool enable) {}
#endif

bool dpu_plane_reuse_sspps(struct drm_plane *plane,
			   const struct drm_plane_state *old,
			   const struct drm_plane_state *new,
			   const struct drm_crtc_state *crtc_state,
			   const struct dpu_global_state *global_state);

int dpu_assign_plane_resources(struct dpu_global_state *global_state,
			       struct drm_atomic_commit *state,
			       struct drm_crtc *crtc,
			       struct drm_plane_state **states,
			       unsigned int num_planes);

void dpu_plane_calc_perf(const struct drm_plane_state *state,
			 const struct drm_display_mode *mode,
			 u64 *bw, u64 *clk);

#endif /* _DPU_PLANE_H_ */
