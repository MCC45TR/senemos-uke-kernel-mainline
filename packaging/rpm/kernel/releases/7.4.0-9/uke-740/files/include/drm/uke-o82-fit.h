/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _DRM_UKE_O82_FIT_H
#define _DRM_UKE_O82_FIT_H

#include <linux/math64.h>
#include <linux/of.h>
#include <drm/drm_modes.h>
#include <drm/drm_rect.h>

#define O82_HD_WIDTH 1200
#define O82_HD_HEIGHT 801

/* Render sizes with the native panel's exact 400:267 aspect ratio. */
static const struct drm_display_mode qcom_uke_o82_render_sizes[] = {
	{ DRM_MODE("2000x1335", DRM_MODE_TYPE_DRIVER, 0,
		   2000, 2048, 2080, 2160, 0, 1335, 1338, 1343, 1376, 0,
		   DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC) },
	{ DRM_MODE("2400x1602", DRM_MODE_TYPE_DRIVER, 0,
		   2400, 2448, 2480, 2560, 0, 1602, 1605, 1610, 1643, 0,
		   DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC) },
	{ DRM_MODE("1200x801", DRM_MODE_TYPE_DRIVER, 0,
		   O82_HD_WIDTH, 1248, 1280, 1360, 0,
		   O82_HD_HEIGHT, 804, 809, 842, 0,
		   DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC) },
};

#define O82_NATIVE_WIDTH 3200
#define O82_NATIVE_HEIGHT 2136

/* Qualified 30, 48, 50, 60, 90, 120 and 144 Hz timings from o82_modes. */
#define O82_NATIVE_MODE(clk, ht, vt) { \
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, clk, \
		 O82_NATIVE_WIDTH, (ht) - 64, (ht) - 32, ht, 0, \
		 O82_NATIVE_HEIGHT, (vt) - 148, (vt) - 146, vt, 0, 0) \
}

static const struct drm_display_mode qcom_uke_o82_native_modes[] = {
	O82_NATIVE_MODE(804988, 3872, 6930),
	O82_NATIVE_MODE(804988, 3872, 4331),
	O82_NATIVE_MODE(804988, 3872, 4158),
	O82_NATIVE_MODE(967428, 3490, 4620),
	O82_NATIVE_MODE(804988, 3872, 2310),
	O82_NATIVE_MODE(967428, 3490, 2310),
	O82_NATIVE_MODE(1097712, 3300, 2310),
};
#undef O82_NATIVE_MODE

static inline bool qcom_uke_o82_fit_panel(const struct device_node *panel)
{
	return of_machine_is_compatible("xiaomi,uke") &&
	       of_machine_is_compatible("qcom,sm7675") &&
	       (of_device_is_compatible(panel, "xiaomi,o82-42-02-0b") ||
		of_device_is_compatible(panel, "xiaomi,o82-36-02-0a")) &&
	       of_property_read_bool(panel, "xiaomi,oem-refresh-modes") &&
	       !of_property_read_bool(panel, "xiaomi,initial-60hz-only") &&
	       !of_property_read_bool(panel, "xiaomi,initial-120hz-only");
}

static inline void qcom_uke_o82_make_render_mode(struct drm_display_mode *mode,
						   unsigned int size, unsigned int timing)
{
	const struct drm_display_mode *scanout = &qcom_uke_o82_native_modes[timing];
	unsigned int pixels, scanout_pixels;

	*mode = qcom_uke_o82_render_sizes[size];

	pixels = mode->htotal * mode->vtotal;
	scanout_pixels = scanout->htotal * scanout->vtotal;
	mode->clock = DIV_ROUND_CLOSEST_ULL((u64)pixels * scanout->clock,
					   scanout_pixels * 10) * 10;
}

static inline const struct drm_display_mode *
qcom_uke_o82_render_scanout(const struct drm_display_mode *mode)
{
	struct drm_display_mode render;
	unsigned int size, timing;

	for (size = 0; size < ARRAY_SIZE(qcom_uke_o82_render_sizes); size++)
		if (mode->hdisplay == qcom_uke_o82_render_sizes[size].hdisplay &&
		    mode->vdisplay == qcom_uke_o82_render_sizes[size].vdisplay)
			break;
	if (size == ARRAY_SIZE(qcom_uke_o82_render_sizes))
		return NULL;

	for (timing = 0; timing < ARRAY_SIZE(qcom_uke_o82_native_modes); timing++) {
		qcom_uke_o82_make_render_mode(&render, size, timing);
		if (drm_mode_equal(mode, &render))
			return &qcom_uke_o82_native_modes[timing];
	}
	return NULL;
}

/* Identify render-size changes that retain the stock physical scanout. */
static inline bool qcom_uke_o82_same_scanout_render_change(
		const struct drm_display_mode *old_mode,
		const struct drm_display_mode *new_mode,
		const struct drm_display_mode *old_scanout,
		const struct drm_display_mode *new_scanout)
{
	const struct drm_display_mode *old_fit = qcom_uke_o82_render_scanout(old_mode);
	const struct drm_display_mode *new_fit = qcom_uke_o82_render_scanout(new_mode);

	if ((!old_fit && !new_fit) ||
	    (old_mode->hdisplay == new_mode->hdisplay &&
	     old_mode->vdisplay == new_mode->vdisplay))
		return false;

	return drm_mode_equal(old_scanout, new_scanout) &&
	       drm_mode_equal(old_scanout, old_fit ? old_fit : old_mode) &&
	       drm_mode_equal(new_scanout, new_fit ? new_fit : new_mode);
}

/*
 * First manual RGB888 trial. Preserve the fitted eight-lane 1.18919 Gbit/s
 * link: floor(1189190000 * 8 / 24 / 1000) = 396396 kHz. The existing
 * render mode's horizontal timings and the 60 Hz OEM vertical sync/back
 * porch are retained. The front porch supplies the remainder of the frame.
 */
static const struct drm_display_mode qcom_uke_o82_rgb888_60hz = {
	DRM_MODE("2000x1335", DRM_MODE_TYPE_DRIVER, 396396,
		 2000, 2048, 2080, 2160, 0, 1335, 2911, 2913, 3059, 0,
		 DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC)
};

/*
 * Keep the stock 30 Hz active raster, horizontal timing, VBP and VSYNC.
 * At the same four-lane RGB888 byte clock, retaining the stock VFP would
 * halve the refresh. Use the nearest Vtotal at 30 Hz and retain DPU scaling.
 */
static const struct drm_display_mode qcom_uke_o82_rgb888_native_30hz = {
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, 396396,
		 O82_NATIVE_WIDTH, 3808, 3840, 3872, 0,
		 O82_NATIVE_HEIGHT, 3264, 3266, 3412, 0, 0)
};

/*
 * Keep the fitted byte clock and native raster. Scale the shortest OEM
 * horizontal blanking from the 30-bit pixel clock to the 24-bit clock,
 * rounding each interval up. Adjust only VFP between the two raw rates.
 */
#define O82_RGB888_NATIVE_MODE(vt) { \
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, 396396, \
		 O82_NATIVE_WIDTH, 3248, 3288, 3328, 0, \
		 O82_NATIVE_HEIGHT, (vt) - 148, (vt) - 146, vt, 0, 0) \
}
static const struct drm_display_mode qcom_uke_o82_rgb888_native_48hz =
	O82_RGB888_NATIVE_MODE(2481);
static const struct drm_display_mode qcom_uke_o82_rgb888_native_50hz =
	O82_RGB888_NATIVE_MODE(2382);
#undef O82_RGB888_NATIVE_MODE

/*
 * Preserve the fitted four-lane byte clock and 30-bit link format. At
 * 158558400 Hz per link, the stock half-width total of 1936 gives
 * 81900 lines/s and 2730 lines for 30 Hz. Only the vertical front porch
 * differs from the stock 30 Hz raster.
 */
static const struct drm_display_mode qcom_uke_o82_rgb101010_native_30hz = {
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, 317117,
		 O82_NATIVE_WIDTH, 3808, 3840, 3872, 0,
		 O82_NATIVE_HEIGHT, 2582, 2584, 2730, 0, 0)
};

/*
 * Timing-only receiver control for the 30-bit raw trial. The same 158.5584
 * MHz clock needs 1936 compressed cycles to match the raw line frequency.
 * The compressed active width is 427 cycles, so the additional
 * 1173 cycles go in the horizontal front porch.
 */
static const struct drm_display_mode qcom_uke_o82_dsc_cadence_30hz = {
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, 509254,
		 O82_NATIVE_WIDTH, 6154, 6186, 6218, 0,
		 O82_NATIVE_HEIGHT, 2582, 2584, 2730, 0, 0)
};

/* 158.5584 MHz / 864 matches the RGB888 control's 198.198 MHz / 1080. */
static const struct drm_display_mode qcom_uke_o82_dsc_cadence_60hz = {
	DRM_MODE("3200x2136", DRM_MODE_TYPE_DRIVER, 747647,
		 O82_NATIVE_WIDTH, 4010, 4042, 4074, 0,
		 O82_NATIVE_HEIGHT, 2911, 2913, 3059, 0, 0)
};

static inline bool qcom_uke_o82_dsc_cadence_link_mode(const struct drm_display_mode *mode)
{
	return drm_mode_equal(mode, &qcom_uke_o82_dsc_cadence_30hz) ||
	       drm_mode_equal(mode, &qcom_uke_o82_dsc_cadence_60hz);
}

static inline bool qcom_uke_o82_hd_render_size(const struct drm_display_mode *mode)
{
	return mode->hdisplay == O82_HD_WIDTH && mode->vdisplay == O82_HD_HEIGHT;
}

static inline const struct drm_display_mode *qcom_uke_o82_dsc_cadence_scanout(
		const struct drm_display_mode *mode, const struct drm_display_mode *stock)
{
	/* Qualify the HD fit with the stock panel timing first. */
	if (qcom_uke_o82_hd_render_size(mode))
		return NULL;
	if (stock == &qcom_uke_o82_native_modes[0] ||
	    drm_mode_equal(mode, &qcom_uke_o82_native_modes[0]))
		return &qcom_uke_o82_dsc_cadence_30hz;
	if (stock == &qcom_uke_o82_native_modes[3] ||
	    drm_mode_equal(mode, &qcom_uke_o82_native_modes[3]))
		return &qcom_uke_o82_dsc_cadence_60hz;
	return NULL;
}

static inline bool qcom_uke_o82_rgb101010_link_mode(const struct drm_display_mode *mode)
{
	return drm_mode_equal(mode, &qcom_uke_o82_rgb101010_native_30hz);
}

static inline bool qcom_uke_o82_rgb888_link_mode(const struct drm_display_mode *mode)
{
	return drm_mode_equal(mode, &qcom_uke_o82_rgb888_60hz) ||
	       drm_mode_equal(mode, &qcom_uke_o82_rgb888_native_30hz) ||
	       drm_mode_equal(mode, &qcom_uke_o82_rgb888_native_48hz) ||
	       drm_mode_equal(mode, &qcom_uke_o82_rgb888_native_50hz);
}

static inline bool qcom_uke_o82_raw_link_mode(const struct drm_display_mode *mode)
{
	return qcom_uke_o82_rgb888_link_mode(mode) ||
	       qcom_uke_o82_rgb101010_link_mode(mode);
}

static inline const struct drm_display_mode *qcom_uke_o82_rgb888_scanout(
		const struct drm_display_mode *mode)
{
	const struct drm_display_mode *stock;

	if (qcom_uke_o82_hd_render_size(mode))
		return NULL;
	stock = qcom_uke_o82_render_scanout(mode);
	if (stock == &qcom_uke_o82_native_modes[0] ||
	    drm_mode_equal(mode, &qcom_uke_o82_native_modes[0]))
		return &qcom_uke_o82_rgb888_native_30hz;
	if (stock == &qcom_uke_o82_native_modes[1] ||
	    drm_mode_equal(mode, &qcom_uke_o82_native_modes[1]))
		return &qcom_uke_o82_rgb888_native_48hz;
	if (stock == &qcom_uke_o82_native_modes[2] ||
	    drm_mode_equal(mode, &qcom_uke_o82_native_modes[2]))
		return &qcom_uke_o82_rgb888_native_50hz;
	if (stock == &qcom_uke_o82_native_modes[3] &&
	    mode->hdisplay == qcom_uke_o82_render_sizes[0].hdisplay)
		return &qcom_uke_o82_rgb888_60hz;
	return NULL;
}

static inline const struct drm_display_mode *qcom_uke_o82_rgb101010_scanout(
		const struct drm_display_mode *mode)
{
	if (qcom_uke_o82_rgb888_scanout(mode) == &qcom_uke_o82_rgb888_native_30hz)
		return &qcom_uke_o82_rgb101010_native_30hz;
	return NULL;
}

static inline bool qcom_uke_o82_fitted_scanout(const struct drm_display_mode *mode,
					     const struct drm_display_mode *adjusted)
{
	const struct drm_display_mode *stock = qcom_uke_o82_render_scanout(mode);
	const struct drm_display_mode *trial;

	if (stock && drm_mode_equal(adjusted, stock))
		return true;
	if (qcom_uke_o82_dsc_cadence_link_mode(adjusted))
		trial = qcom_uke_o82_dsc_cadence_scanout(mode, stock);
	else if (qcom_uke_o82_rgb101010_link_mode(adjusted))
		trial = qcom_uke_o82_rgb101010_scanout(mode);
	else
		trial = qcom_uke_o82_rgb888_scanout(mode);
	return trial && trial->hdisplay == O82_NATIVE_WIDTH && drm_mode_equal(adjusted, trial);
}

static inline bool qcom_uke_o82_raw_trial_panel(const struct device_node *panel)
{
	return qcom_uke_o82_fit_panel(panel) &&
	       of_device_is_compatible(panel, "xiaomi,o82-42-02-0b");
}

static inline void qcom_uke_o82_fit_rect(struct drm_rect *rect,
					const struct drm_display_mode *mode)
{
	/* Atomic plane clipping precedes this transform, so edges are in bounds. */
	rect->x1 = rect->x1 * O82_NATIVE_WIDTH / mode->hdisplay;
	rect->x2 = rect->x2 * O82_NATIVE_WIDTH / mode->hdisplay;
	rect->y1 = rect->y1 * O82_NATIVE_HEIGHT / mode->vdisplay;
	rect->y2 = rect->y2 * O82_NATIVE_HEIGHT / mode->vdisplay;
}

#endif
