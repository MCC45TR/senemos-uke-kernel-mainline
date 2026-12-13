// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the real SST atomic selection, VSC packing and CDM coefficients. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint64_t u64;
#define BIT(n) (1U << (n))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define min3(a, b, c) min(min(a, b), c)
#define round_down(a, b) ((a) & ~((b) - 1))
#define DIV_ROUND_UP_ULL(a, b) (((a) + (b) - 1) / (b))
#define WARN(c, ...) assert(!(c))
#define READ_ONCE(x) (x)
#define guard(x) lock
#define lock(x) ((void)0)
#define container_of(p, t, field) ((t *)((char *)(p) - offsetof(t, field)))
#define DP_SDP_VSC 7
#define DP_COLORIMETRY_DEFAULT 0
#define DP_COLORIMETRY_BT2020_RGB 6
#define DP_COLORIMETRY_BT2020_YCC 7
#define DP_DYNAMIC_RANGE_CTA 1
#define DP_DYNAMIC_RANGE_VESA 0
#define DP_CONTENT_TYPE_NOT_DEFINED 0
#define DRM_OUTPUT_COLOR_FORMAT_YCBCR422 2
#define DRM_MODE_FLAG_INTERLACE BIT(4)
#define HDMI_EOTF_TRADITIONAL_GAMMA_SDR 0
#define DP_HW_VERSION_1_0 1
#define DRM_MODE_CONNECTOR_DSI 16
#define EDID_LENGTH 128
#define CEA_EXT 2
enum dp_pixelformat { DP_PIXELFORMAT_RGB, DP_PIXELFORMAT_YUV422 = 2, DP_PIXELFORMAT_YUV420 };
enum drm_colorspace { DRM_MODE_COLORIMETRY_DEFAULT, DRM_MODE_COLORIMETRY_BT2020_RGB = 9,
		      DRM_MODE_COLORIMETRY_BT2020_YCC };
struct edid { u8 base[126], extensions, checksum, cta[128]; };
struct drm_dp_vsc_sdp {
	unsigned sdp_type, revision, length, pixelformat, bpc;
	unsigned dynamic_range, content_type, colorimetry;
};
struct dp_sdp { struct { u8 HB0, HB1, HB2, HB3; } sdp_header; u8 db[32]; };
struct drm_display_mode { unsigned clock, hdisplay, flags; bool raw; };
struct drm_display_info { unsigned bpc, color_formats, max_tmds_clock; bool is_hdmi; };
struct drm_connector {
	int connector_type;
	struct drm_connector_state *state;
	struct drm_display_info display_info;
};
struct drm_crtc_state { struct drm_display_mode adjusted_mode; };
struct drm_atomic_commit {
	struct drm_connector *panel;
	struct drm_connector_state *next;
	struct drm_crtc_state *crtc;
};
struct drm_connector_list_iter { struct drm_connector *panel; };
struct drm_connector_state {
	struct drm_connector *connector;
	struct drm_atomic_commit *state;
	unsigned colorspace, max_requested_bpc, hdr_output_metadata;
	bool crtc;
};
struct msm_dp_link_info { unsigned rate, num_lanes; };
struct link { struct msm_dp_link_info link_caps; bool vsc_sdp_supported; };
struct bridge { bool ycbcr_420_allowed; };
struct msm_dp { bool mst_active, is_edp; struct bridge *bridge; };
struct panel { bool dsc_requested, dsc_force, dsc_failed, dpcd; unsigned hw_revision; };
struct msm_dp_display_private {
	struct msm_dp msm_dp_display;
	struct panel *panel;
	struct link *link;
	struct edid *cached_edid;
	bool plugged, sst_link_unavailable, wide_bus_supported;
};
struct msm_dp_bridge_state {
	unsigned bpp, uncompressed_bpp, pixel_format, colorspace, dsc;
	bool hdr_enabled, vsc_enabled;
	struct dp_sdp hdr_sdp, vsc_sdp;
};
struct dpu_csc_cfg {
	uint32_t csc_mv[9], csc_pre_bv[3], csc_post_bv[3], csc_pre_lv[6], csc_post_lv[6];
};
#define drm_modeset_lock_assert_held(x) ((void)0)
#define drm_connector_list_iter_begin(d, i) ((i)->panel = state->panel)
#define drm_for_each_connector_iter(c, i) for ((c) = (i)->panel; (c); (c) = NULL)
#define drm_connector_list_iter_end(i) ((void)0)
#define drm_atomic_get_new_connector_state(s, c) ((s)->next)
#define drm_atomic_get_new_crtc_state(s, c) ((s)->crtc)
#define qcom_uke_o82_raw_link_mode(m) ((m)->raw)
#define drm_edid_raw(x) (x)
#define of_machine_is_compatible(x) true
#define of_device_is_compatible(d, x) true
#define drm_dp_is_branch(x) (x)
#define drm_mode_is_420_only(i, m) false
#define msm_dp_sdr_420_fallback(d, i, m) false
#define msm_dp_utils_pack_hdr_sdp(c, s) ((s)->db[2] = (c)->hdr_output_metadata, 0)
#define msm_dp_dsc_prepare_sst(c, f, m, depth, r, n, out) (*(out) = 2, 0)
#include "hdr-under-test.h"

static void check_matrix(void)
{
	const struct dpu_csc_cfg *cfg = &dpu_csc10_rgb2yuv_2020l;
	const double kr = 0.2627, kb = 0.0593;

	for (int r = 0; r < 2; r++)
		for (int g = 0; g < 2; g++)
			for (int b = 0; b < 2; b++) {
				double y = kr*r + (1-kr-kb)*g + kb*b;
				double ref[] = {64 + 876*y, 512 + 448*(b-y)/(1-kb),
						512 + 448*(r-y)/(1-kr)};
				for (int i = 0; i < 3; i++) {
					const uint32_t *a = cfg->csc_mv + 3*i;
					double err = cfg->csc_post_bv[i] - ref[i] + 1023.0 *
						((int32_t)a[0]*r + (int32_t)a[1]*g +
						 (int32_t)a[2]*b) / 65536.0;
					assert(err > -1.5 && err < 1.5);
					if (i && r == g && g == b)
						assert(err == 0);
				}
			}
}

void test_dp_hdr(void)
{
	struct drm_display_mode mode = { .clock = 594000, .hdisplay = 3840 };
	struct drm_connector_state live = { .crtc = true }, detach = { 0 };
	struct drm_connector dsi = { .connector_type = DRM_MODE_CONNECTOR_DSI, .state = &live };
	struct drm_crtc_state raw = { .adjusted_mode.raw = true };
	struct drm_atomic_commit commit = { .panel = &dsi };
	struct drm_connector sink = { .display_info = { .bpc = 10,
		.color_formats = BIT(DRM_OUTPUT_COLOR_FORMAT_YCBCR422) } };
	struct drm_connector_state cs = { .connector = &sink, .state = &commit,
		.colorspace = DRM_MODE_COLORIMETRY_BT2020_RGB, .max_requested_bpc = 10,
		.hdr_output_metadata = 2 };
	struct bridge bridge = { true };
	struct link link = { {810000, 2}, true };
	struct panel panel = { .dsc_requested = true, .hw_revision = 1 };
	struct edid edid = { .extensions = 1, .cta = {2, 3, 8, 0, 0xe3, 5, 0xc3, 0} };
	struct msm_dp_display_private dp = { .msm_dp_display.bridge = &bridge,
		.panel = &panel, .link = &link, .cached_edid = &edid,
		.plugged = true, .wide_bus_supported = true };
	struct msm_dp_bridge_state s = { 0 };
#define CHECK() msm_dp_display_atomic_check(&dp.msm_dp_display, &mode, &cs, &s)
	assert(!CHECK());
	assert(!s.dsc && s.bpp == 30 && s.pixel_format == DP_PIXELFORMAT_YUV422);
	assert(s.hdr_enabled && s.hdr_sdp.db[2] == 2 && s.vsc_enabled);
	assert(s.vsc_sdp.db[16] == 0x27 && s.vsc_sdp.db[17] == 0x82);
	assert(cs.colorspace == DRM_MODE_COLORIMETRY_BT2020_RGB);
	assert(!CHECK() && !s.dsc);
	commit.next = &detach;
	/* Plasma drops the DSI CRTC before the keyboard takes its lease. */
	assert(!CHECK() && !s.dsc && s.bpp == 30 && s.pixel_format == DP_PIXELFORMAT_YUV422);
	assert(s.hdr_enabled && s.vsc_sdp.db[16] == 0x27);
	dsi.state = &detach;
	commit.next = NULL;
	assert(!CHECK() && !s.dsc && s.pixel_format == DP_PIXELFORMAT_YUV422);
	commit.next = &live;
	assert(!CHECK() && !s.dsc && s.pixel_format == DP_PIXELFORMAT_YUV422);
	/* Without a DSI connector a genuine DP-only device can use the pair. */
	commit.panel = NULL;
	assert(!CHECK() && s.dsc == 2 && s.vsc_sdp.db[16] == 6);
	commit.panel = &dsi;
	dsi.state = &live;
	commit.next = &live;
	live.crtc = true;
	commit.crtc = &raw;
	assert(!CHECK() && s.dsc == 2);
	commit.crtc = NULL;
	link.link_caps.num_lanes = 4;
	assert(!CHECK() && !s.dsc && s.pixel_format == DP_PIXELFORMAT_RGB);
	link.link_caps.num_lanes = 2;
	mode.clock = 297000;
	assert(!CHECK() && !s.dsc && s.pixel_format == DP_PIXELFORMAT_RGB);
	mode.clock = 594000;
	for (int i = 0; i < 13; i++) {
		struct drm_display_info old = sink.display_info;
		switch (i) {
		case 0: panel.dsc_force = true; break;
		case 1: panel.dpcd = true; break;
		case 2: link.vsc_sdp_supported = false; break;
		case 3: link.link_caps.rate = 540000; break;
		case 4: sink.display_info.color_formats = 0; break;
		case 5: edid.cta[6] = 0x80; break;
		case 6: edid.cta[2] = 7; break;
		case 7: bridge.ycbcr_420_allowed = false; break;
		case 8: dp.msm_dp_display.mst_active = true; break;
		case 9: dp.msm_dp_display.is_edp = true; break;
		case 10: cs.max_requested_bpc = 8; break;
		case 11: mode.flags = DRM_MODE_FLAG_INTERLACE; break;
		case 12: dp.cached_edid = NULL; break;
		}
		assert(CHECK() || s.pixel_format != DP_PIXELFORMAT_YUV422);
		sink.display_info = old;
		panel.dsc_force = panel.dpcd = false;
		link.vsc_sdp_supported = bridge.ycbcr_420_allowed = true;
		link.link_caps.rate = 810000;
		dp.msm_dp_display.mst_active = dp.msm_dp_display.is_edp = false;
		cs.max_requested_bpc = 10;
		mode.flags = 0;
		dp.cached_edid = &edid;
		edid.cta[2] = 8;
		edid.cta[6] = 0xc3;
	}
	cs.hdr_output_metadata = 0;
	cs.colorspace = DRM_MODE_COLORIMETRY_DEFAULT;
	assert(!CHECK() && !s.hdr_enabled && !s.dsc && s.bpp == 24);
	check_matrix();
	puts("DP HDR 4:2:2, DSI detach, lease, return, raw and absent routes, VSC, 13 exclusions, SDR and BT.2020 passed");
}
