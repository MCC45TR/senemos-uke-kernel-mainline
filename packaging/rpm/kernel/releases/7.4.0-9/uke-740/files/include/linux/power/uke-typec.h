/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_POWER_UKE_TYPEC_H
#define _LINUX_POWER_UKE_TYPEC_H

#include <linux/errno.h>
#include <linux/kconfig.h>
#include <linux/types.h>

struct device;

struct uke_mifc_attachment {
	u64 instance;
	u32 firmware;
	u32 source;
};

#if IS_REACHABLE(CONFIG_BATTERY_QCOM_BATTMGR) && \
	IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER)
int qcom_battmgr_uke_mifc_ready(struct device *pmic,
			      struct uke_mifc_attachment *attachment);
#else
static inline int qcom_battmgr_uke_mifc_ready(struct device *pmic,
					     struct uke_mifc_attachment *attachment)
{
	return -EOPNOTSUPP;
}
#endif

/* The fitted Uke firmware reports 0 for detached, 1 for CC1 and 2 for CC2. */
#if IS_REACHABLE(CONFIG_BATTERY_QCOM_BATTMGR)
int qcom_battmgr_uke_read_cc_orientation(struct device *pmic, u32 *orientation);
#else
static inline int qcom_battmgr_uke_read_cc_orientation(struct device *pmic, u32 *orientation)
{
	return -EOPNOTSUPP;
}
#endif

#endif
