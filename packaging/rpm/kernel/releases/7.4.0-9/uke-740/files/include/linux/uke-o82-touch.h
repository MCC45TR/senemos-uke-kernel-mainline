/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_O82_TOUCH_H
#define UKE_O82_TOUCH_H
#include <linux/kconfig.h>
#include <linux/types.h>

struct drm_panel;
struct notifier_block;

#define UKE_O82_TOUCH_RETAIN 1
#define UKE_O82_TOUCH_RELEASE 2
#define UKE_O82_TOUCH_MUTE 3
#define UKE_O82_TOUCH_UNMUTE 4

/* Confirmed PMK8550 warning edges. Queue work only, never reenter PON. */
#if IS_REACHABLE(CONFIG_INPUT_PM8941_PWRKEY)
int uke_o82_bark_register(struct notifier_block *nb);
void uke_o82_bark_unregister(struct notifier_block *nb);
#else
static inline int uke_o82_bark_register(struct notifier_block *nb) { return 0; }
static inline void uke_o82_bark_unregister(struct notifier_block *nb) {}
#endif

/* A first contact may request a single additional VRR frame, asynchronously. */
void uke_o82_touch_frame(struct drm_panel *panel, u64 stamp, u64 interval);

/* The synchronous callback receives a u64 generation/ready pair. It must not
 * call back into the panel. Registration also delivers the current state.
 * RETAIN returns NOTIFY_STOP only after gesture mode is armed. RELEASE drains
 * gesture I/O before reset or supply removal; both callbacks are synchronous.
 */
int uke_o82_touch_register(struct drm_panel *panel, struct notifier_block *nb);
void uke_o82_touch_unregister(struct drm_panel *panel, struct notifier_block *nb);

#endif
