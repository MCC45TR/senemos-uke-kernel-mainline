#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
msm="$1/drivers/gpu/drm/msm"
{
	sed -n '/^ssize_t drm_dp_vsc_sdp_pack(/,/^}/p' "$1/drivers/gpu/drm/display/drm_dp_helper.c"
	sed -n '/^bool msm_dp_utils_link_fits(/,/^}/p; /^bool msm_dp_utils_tmds_fits(/,/^}/p;
		/^int msm_dp_utils_select_bpp(/,/^}/p; /^int msm_dp_utils_pack_vsc_sdp(/,/^}/p' "$msm/dp/dp_utils.c"
	sed -n '/^static bool msm_dp_sdr_422_fallback(/,/^}/p;
		/^static bool msm_dp_has_bt2020_ycc(/,/^}/p;
		/^static bool msm_dp_panel_uses_pair(/,/^}/p;
		/^static bool msm_dp_hdr_422_fits(/,/^}/p;
		/^int msm_dp_display_atomic_check(/,/^}/p' "$msm/dp/dp_display.c"
	sed -n '/^static const struct dpu_csc_cfg dpu_csc10_rgb2yuv_2020l = {/,/^};/p' "$msm/disp/dpu1/dpu_encoder.c"
} >"$2/hdr-under-test.h"
