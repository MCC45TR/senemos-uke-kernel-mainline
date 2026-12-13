#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=$(realpath -e -- "${1:?Pass the prepared Linux source tree}")
fixtures=$(cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

extract() {
    awk -v name="$2" '
        $0 ~ "^[[:alnum:]_ ]+ " name "\\(" { emit=1; found=1 }
        emit { print }
        emit && /^}/ { exit }
        END { if (!found) exit 1 }
    ' "$1"
}

drm="$tree/drivers/gpu/drm/msm/disp/dpu1"
{
    for function in _dpu_rm_reserve_lms _dpu_rm_pingpong_next_index \
        _dpu_rm_pingpong_dsc_check _dpu_rm_dsc_alloc _dpu_rm_dsc_alloc_pair \
        _dpu_rm_reserve_dsc _dpu_rm_make_reservation _dpu_rm_clear_mapping \
        dpu_rm_release dpu_rm_reserve; do
        extract "$drm/dpu_rm.c" "$function"
    done
    extract "$drm/dpu_kms.c" dpu_kms_prepare_resources
} > "$work/dsc-kernel.inc"

psy="$tree/drivers/usb/typec/ucsi/psy.c"
{
    for function in ucsi_uke_source_pdos_current ucsi_uke_selected_source_pdo \
        ucsi_uke_psy_get_contract ucsi_uke_psy_get_power; do
        extract "$psy" "$function"
    done
} > "$work/pd-kernel.inc"

flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-sign-compare -UNDEBUG)
if [[ ${UKE_SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=undefined -fno-sanitize-recover=all)
fi
for test in dsc pd; do
    "${CC:-cc}" "${flags[@]}" -I"$work" "$fixtures/uke-dock-$test.c" -o "$work/$test"
    "$work/$test"
done
