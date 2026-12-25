// SPDX-License-Identifier: GPL-2.0-only
#ifndef _LINUX_USB_UKE_UCSI_ATTACH_H
#define _LINUX_USB_UKE_UCSI_ATTACH_H

struct notifier_block;

#if IS_REACHABLE(CONFIG_TYPEC_UCSI)
int uke_ucsi_register_sink_attach(struct notifier_block *notifier);
void uke_ucsi_unregister_sink_attach(struct notifier_block *notifier);
#else
static inline int uke_ucsi_register_sink_attach(struct notifier_block *notifier)
{
	return 0;
}

static inline void uke_ucsi_unregister_sink_attach(struct notifier_block *notifier) {}
#endif

#endif
