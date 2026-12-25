/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_SOC_QCOM_UKE_PLATFORM_PROFILE_H
#define _LINUX_SOC_QCOM_UKE_PLATFORM_PROFILE_H

#include <linux/kconfig.h>
#include <linux/types.h>

struct device;

#if IS_REACHABLE(CONFIG_QCOM_UKE_PLATFORM_PROFILE)
bool qcom_uke_gpu_frame_deadline(struct device *gpu);
bool qcom_uke_gpu_needs_deadline_boost(struct device *gpu);
#else
static inline bool qcom_uke_gpu_frame_deadline(struct device *gpu)
{
	return true;
}

static inline bool qcom_uke_gpu_needs_deadline_boost(struct device *gpu)
{
	return true;
}
#endif

#endif
