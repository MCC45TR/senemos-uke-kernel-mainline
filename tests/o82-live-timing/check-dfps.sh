#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
tree=$(realpath -e "$1")
fixture=$(cd "$(dirname "$0")" && pwd -P)
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT
msm="$tree/drivers/gpu/drm/msm"
sed -n '/^static bool dpu_kms_same_scanout_resources(/,/^static void dpu_kms_flush_commit(/{ /^static void dpu_kms_flush_commit(/d;p; }'     "$msm/disp/dpu1/dpu_kms.c" > "$work/actual-dpu.inc"
sed -n '/^static unsigned int msm_uke_dfps_prepare(/,/^}/p' "$msm/msm_atomic.c" > "$work/actual-msm.inc"
grep -q '^static unsigned int msm_uke_dfps_prepare(' "$work/actual-msm.inc"
build_flags=()
if [[ ${2:-} == baseline ]]; then
    build_flags+=(-DBASELINE)
else
    grep -q '^static bool dpu_kms_prepare_dfps(' "$work/actual-dpu.inc"
fi
"${CC:-gcc}" -std=gnu11 -Wall -Wextra -Werror -g -no-pie \
    -fsanitize=address,undefined "${build_flags[@]}" -I "$work" "$fixture/check-dfps.c" -o "$work/check"
"$work/check"
