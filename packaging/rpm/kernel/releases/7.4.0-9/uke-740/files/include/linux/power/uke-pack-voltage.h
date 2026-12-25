/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_POWER_UKE_PACK_VOLTAGE_H
#define _LINUX_POWER_UKE_PACK_VOLTAGE_H

/* Sleepable, one live reading in microvolts. The output changes on success. */
int qcom_battmgr_uke_read_pack_voltage_uv(int *voltage_uv);

#endif
