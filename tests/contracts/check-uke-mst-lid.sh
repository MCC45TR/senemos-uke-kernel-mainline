#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=$(realpath -e -- "${1:?Pass the prepared kernel tree}")
assets=$(dirname -- "$(realpath -- "$0")")
driver=$tree/drivers/gpu/drm/msm/dp/dp_mst_drm.c
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
flags=(-std=c11 -O2 -Wall -Wextra -Werror)
if [[ ${UKE_SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=undefined -fno-sanitize-recover=all)
fi
awk '
    /^static bool msm_dp_mst_lid_allows_dsc\(/ { emit=1 }
    /^static void msm_dp_mst_lid_raw_format\(/ { exit }
    emit { print }
' "$driver" > "$tmp/lid-selection.inc"
test -s "$tmp/lid-selection.inc"
"${CC:-cc}" "${flags[@]}" -I "$tmp" "$assets/uke-mst-lid.c" -o "$tmp/fixture"
"$tmp/fixture"
