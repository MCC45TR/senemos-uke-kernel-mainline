/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_UKE_DISPLAY_H
#define _LINUX_QCOM_UKE_DISPLAY_H
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/kconfig.h>

/* Call only with display VBIF drained and verified core reset asserted.
 * Old firmware context banks remain reserved; this retires unsecure SMRs only.
 */
#if IS_REACHABLE(CONFIG_ARM_SMMU)
int qcom_uke_display_release(struct device *supplier, struct device *display);
#else
static inline int qcom_uke_display_release(struct device *supplier,
					 struct device *display)
{
	return -ENODEV;
}
#endif

struct mipi_dsi_device;
struct mipi_dsi_msg;
struct drm_panel;
struct drm_connector;
struct drm_display_mode;
struct drm_crtc_state;

/* Internal-panel correction carried by the DPU atomic state. */
#if IS_REACHABLE(CONFIG_DRM_MSM) && IS_ENABLED(CONFIG_DRM_MSM_DPU)
u32 qcom_uke_dpu_panel_balance(const struct drm_crtc_state *state,
			    const struct drm_connector *connector);
int qcom_uke_dpu_set_panel_balance(struct drm_crtc_state *state,
				 const struct drm_connector *connector,
				 u16 red, u16 blue);
#else
static inline u32 qcom_uke_dpu_panel_balance(const struct drm_crtc_state *state,
					   const struct drm_connector *connector)
{
	return 0;
}

static inline int qcom_uke_dpu_set_panel_balance(struct drm_crtc_state *state,
					       const struct drm_connector *connector,
					       u16 red, u16 blue)
{
	return -EOPNOTSUPP;
}
#endif

/* Registered by the panel so modular MSM never depends on its client module. */
struct qcom_uke_o82_dfps_ops {
	bool (*check)(struct drm_panel *panel, const struct drm_display_mode *old,
		      const struct drm_display_mode *new_mode);
	int (*apply)(struct drm_panel *panel, const struct drm_display_mode *old,
		     const struct drm_display_mode *new_mode, bool before);
};

/* Synchronous, exact O82 four-packet HS TP-FPS group; no queued state. */
#if IS_REACHABLE(CONFIG_DRM_MSM) && IS_ENABLED(CONFIG_DRM_MSM_DSI)
/* Refresh metadata from the actual probed modes; performs no hardware writes. */
void qcom_uke_dsi_update_vrr(struct mipi_dsi_device *dsi,
		struct drm_connector *connector);
int qcom_uke_dsi_tp_fps_batch(struct mipi_dsi_device *dsi,
			      const struct mipi_dsi_msg *msgs);
int qcom_uke_dsi_pen_clear_batch(struct mipi_dsi_device *dsi,
				 const struct mipi_dsi_msg *msgs);
/* NULL ops unregisters and waits for in-flight callbacks. */
int qcom_uke_dsi_dfps_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel, const struct qcom_uke_o82_dfps_ops *ops);
/* NULL apply unregisters and waits for the last atomic ABM update. */
int qcom_uke_dsi_abm_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel,
		int (*apply)(struct drm_panel *panel, unsigned int level));
/* One bounded LP ON chunk, selected by an explicit O82 panel profile. */
int qcom_uke_dsi_on_batch(struct mipi_dsi_device *dsi,
			 const struct mipi_dsi_msg *msgs, unsigned int count);
/* Exact O82 post-start normal-pixel or dimming LP group. */
int qcom_uke_dsi_lp_batch(struct mipi_dsi_device *dsi,
			 const struct mipi_dsi_msg *msgs, unsigned int count);
#else
static inline void qcom_uke_dsi_update_vrr(struct mipi_dsi_device *dsi,
		struct drm_connector *connector)
{
}
static inline int qcom_uke_dsi_tp_fps_batch(struct mipi_dsi_device *dsi,
					 const struct mipi_dsi_msg *msgs)
{
	return -EOPNOTSUPP;
}
static inline int qcom_uke_dsi_pen_clear_batch(struct mipi_dsi_device *dsi,
					 const struct mipi_dsi_msg *msgs)
{
	return -EOPNOTSUPP;
}
static inline int qcom_uke_dsi_dfps_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel, const struct qcom_uke_o82_dfps_ops *ops)
{
	return -EOPNOTSUPP;
}
static inline int qcom_uke_dsi_abm_register(struct mipi_dsi_device *dsi,
		struct drm_panel *panel,
		int (*apply)(struct drm_panel *panel, unsigned int level))
{
	return -EOPNOTSUPP;
}
static inline int qcom_uke_dsi_on_batch(struct mipi_dsi_device *dsi,
				      const struct mipi_dsi_msg *msgs, unsigned int count)
{
	return -EOPNOTSUPP;
}
static inline int qcom_uke_dsi_lp_batch(struct mipi_dsi_device *dsi,
				      const struct mipi_dsi_msg *msgs, unsigned int count)
{
	return -EOPNOTSUPP;
}
#endif
#endif
