// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
struct device_attribute { int unused; };
struct msm_dp_panel {
	unsigned dpcd[4], hw_revision, lane_limit, dsc_fallbacks, dsc_uncorrected;
	int dsc_last_error;
	bool hdr_active, dsc_active, dsc_counter_valid, dsc_requested, dsc_force, dsc_failed;
	struct { unsigned bpp; } msm_dp_mode;
	struct { struct { unsigned bits_per_pixel, slice_count; } dsc; } dsc;
};
struct link {
	struct { unsigned num_lanes, rate; } link_params, link_caps;
	unsigned max_dp_lanes;
	bool vsc_sdp_supported;
};
struct msm_dp_display_private {
	struct msm_dp_panel *panel;
	struct link *link;
	bool plugged, link_failed, sst_link_unavailable, sink_mst_capable;
	struct { unsigned active_stream_cnt; bool mst_active, msm_dp_mst; } msm_dp_display;
};
struct device { struct msm_dp_display_private dp; };
#define dev_get_dp_display_private(d) (&(d)->dp)
#define guard(x) lock
#define lock(x) ((void)0)
#define READ_ONCE(v) (v)
#define smp_load_acquire(p) (*(p))
#define DP_DPCD_REV 0
#define drm_dp_max_lane_count(p) 4U
#define msm_dp_ctrl_get_stream_cnt(c) 2U
#define msm_dp_ctrl_get_lane_count(c) 2U
#define sysfs_emit(buf, ...) snprintf(buf, 4096, __VA_ARGS__)
