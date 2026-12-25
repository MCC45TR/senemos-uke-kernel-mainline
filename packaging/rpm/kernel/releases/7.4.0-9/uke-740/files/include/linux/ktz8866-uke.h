/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_KTZ8866_UKE_H
#define _LINUX_KTZ8866_UKE_H
#include <linux/backlight.h>

#if IS_REACHABLE(CONFIG_BACKLIGHT_KTZ8866)
int ktz8866_uke_panel_power(struct backlight_device *bd, bool on);
u64 ktz8866_uke_light_state(void);
#else
static inline u64 ktz8866_uke_light_state(void) { return 0; }
static inline int ktz8866_uke_panel_power(struct backlight_device *bd, bool on)
{
	return on ? backlight_enable(bd) : backlight_disable(bd);
}
#endif
#endif
