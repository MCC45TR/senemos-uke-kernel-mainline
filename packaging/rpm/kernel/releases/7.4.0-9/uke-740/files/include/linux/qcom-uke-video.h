/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_UKE_VIDEO_H
#define _LINUX_QCOM_UKE_VIDEO_H

#include <linux/device.h>
#include <linux/errno.h>
#include <linux/kconfig.h>

/* Caller holds the Iris core lock and keeps the controller clock enabled. */
#if IS_REACHABLE(CONFIG_SM_VIDEOCC_8550)
int qcom_uke_videocc_set_retention(struct device *consumer, bool enable);
#else
static inline int qcom_uke_videocc_set_retention(struct device *consumer, bool enable)
{
	return -EOPNOTSUPP;
}
#endif
#endif
