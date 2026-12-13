#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=$(realpath -e -- "${1:?Pass the prepared Linux source tree}")
tests=$(cd -- "$(dirname -- "$0")" && pwd)
dp=$tree/drivers/gpu/drm/msm/dp
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

awk '/^static int msm_dp_mst_payload_pbn\(/ { emit=1 } emit { print } emit && /^}/ { exit }' \
    "$dp/dp_mst_drm.c" > "$work/packet-budget.inc"
awk '/^static int msm_dp_mst_decoder_enable\(/ { emit=1 } /^static void msm_dp_mst_remove_payload\(/ { exit } emit { print }' \
    "$dp/dp_mst_drm.c" > "$work/decoder.inc"
awk '/^static int msm_dp_ctrl_mst_fec_prepare\(/ { emit=1 } /^static int msm_dp_ctrl_fec_disable\(/ { exit } emit { print }' \
    "$dp/dp_ctrl.c" > "$work/fec.inc"

flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG)
if [[ ${UKE_SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=undefined -fno-sanitize-recover=all)
fi
"${CC:-cc}" "${flags[@]}" -I"$work" "$tests/uke-mst-dsc.c" -o "$work/check"
"$work/check"
