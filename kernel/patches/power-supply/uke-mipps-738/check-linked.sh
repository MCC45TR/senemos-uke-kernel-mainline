#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
cd "$1"
grep -Fxq CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER=y .config
batt=drivers/power/supply/qcom_battmgr.o
ucsi=drivers/usb/typec/ucsi
for obj in "$batt" "$ucsi/ucsi_glink.o" "$ucsi/ucsi.o"; do
    llvm-readelf -h "$obj" | grep -E 'Machine:[[:space:]]+AArch64'
done
llvm-nm --defined-only "$batt" | grep -E ' T qcom_battmgr_uke_mifc_ready$'
llvm-nm -u "$ucsi/ucsi_glink.o" | grep -E ' U qcom_battmgr_uke_mifc_ready$'
llvm-nm --defined-only "$ucsi/ucsi.o" | grep -E ' t ucsi_uke_mifc_host([.].*)?$'
