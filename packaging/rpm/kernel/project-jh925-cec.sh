#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 1 ]]
config=$1
[[ $(grep -Ec '^(# )?CONFIG_DRM_DISPLAY_DP_AUX_CEC([ =]|$)' "$config") == 1 ]]
grep -Fxq 'CONFIG_DRM_DISPLAY_DP_AUX_CEC=y' "$config"
grep -Fxq 'CONFIG_CEC_CORE=m' "$config"
grep -Fxq 'CONFIG_DRM_DISPLAY_HELPER=m' "$config"
sed 's/^CONFIG_DRM_DISPLAY_DP_AUX_CEC=y$/# CONFIG_DRM_DISPLAY_DP_AUX_CEC is not set/' "$config"
