#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e "$2")
(cd "$parent"; sha256sum --strict -c SHA256SUMS)
cd "$1"
f=drivers/power/supply/qcom_battmgr.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp/driver.inc" "$tmp/test"; rmdir "$tmp"' EXIT
git apply --reverse --check --whitespace=error "$here/change.patch"
{
    grep -E '^#define (BATTMGR_(BAT|USB|WLS)_PROPERTY_GET|UKE_INPUT_SUSPEND_GET|BATT_CHG_FULL|BATT_CHG_FULL_DESIGN|BATT_TEMP|BATT_CHG_CTRL_END_THR|BATT_STATUS|BATT_HEALTH|USB_ONLINE|WLS_ONLINE|UKE_USB_REAL_TYPE|UKE_BATT_FCC_WIRE)[[:space:]]' "$f"
    sed -n '/^enum uke_xm_status_property {/,/^};/p
        /^struct qcom_battmgr_property_request {/,/^};/p
        /^enum qcom_battmgr_uke_observation_kind {/,/^struct qcom_battmgr_uke_observation {/{ /^struct qcom_battmgr_uke_observation {/!p; }
        /^struct qcom_battmgr_uke_observation {/,/^};/p
        /^#define UKE_HISTORY_SIZE/,/^struct qcom_battmgr_uke_current_band {/{ /^struct qcom_battmgr_uke_current_band {/!p; }
        /^static int qcom_battmgr_uke_battery_property(.*)$/,/^}/p' "$f"
    sed -n '/^static bool qcom_battmgr_uke_can_publish(.*generation)$/,/^}/p
        /^static bool qcom_battmgr_uke_can_publish(.*generation);$/p
        /^static u32 qcom_battmgr_uke_generation(/,/^}/p
        /^static bool qcom_battmgr_uke_oem_status_property(/,/^}/p
        /^static struct qcom_battmgr_uke_observation$/,/^}/p
        /^static int qcom_battmgr_uke_observation_check(/,/^}/p' "$f"
    echo 'static bool'
    sed -n '/^qcom_battmgr_uke_observation_request_valid(/,/^}/p
        /^static int qcom_battmgr_uke_status_read(/,/^}/p
        /^static bool uke_gauge_value_valid(/,/^}/p
        /^static const struct uke_gauge_profile {/,/^static ssize_t uke_snapshot_show(/{ /^static ssize_t uke_snapshot_show(/!p; }
        /^static ssize_t uke_snapshot_show(/,/^}/p
        /^static ssize_t uke_imbalance_history_show(/,/^}/p
        /^static ssize_t uke_gauge_features_show(/,/^}/p' "$f"
} > "$tmp/driver.inc"
if [[ -n ${3:-} ]]; then cp "$tmp/driver.inc" "$3/driver.inc"; fi
for cc in gcc clang; do
    "$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare -I"$tmp" -I"$parent" "$here/availability.c" -o "$tmp/test"
    "$tmp/test"
done
