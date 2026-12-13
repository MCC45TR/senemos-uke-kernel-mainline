#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=$(realpath -e -- "${1:?Pass the prepared Linux source tree}")
fixtures=$(cd -- "$(dirname -- "$0")" && pwd)
dp="$tree/drivers/gpu/drm/msm/dp"
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

rg '^#define (REG_DP_(COMPRESSION_MODE_CTRL|PPS_[A-Z_]+|SDP_FLUSH)|REG_DP1_(COMPRESSION_MODE_CTRL|SDP_FLUSH)|MMSS_DP_(AUDIO_CFG|DSC_DTO(_COUNT)?|TIMING_ENGINE_EN))\b' \
    "$dp/dp_reg.h" > "$work/packet-regs.inc"
awk '/^void msm_dp_panel_config_dsc\(/ { emit=1 } emit { print } emit && /^}/ { exit }' \
    "$dp/dp_panel.c" > "$work/packet-kernel.inc"

flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG)
if [[ ${UKE_SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=undefined -fno-sanitize-recover=all)
fi
"${CC:-cc}" "${flags[@]}" -I"$work" "$fixtures/uke-dp-pps-banks.c" -o "$work/packet"
"$work/packet"
