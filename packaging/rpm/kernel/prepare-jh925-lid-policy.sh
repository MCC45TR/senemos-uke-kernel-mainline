#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 4 ]]
phase=$1
tree=$(realpath -e -- "$2")
out=$(realpath -m -- "$3")
assets=$(realpath -e -- "$4")
patch=$assets/0004-drm-msm-budget-uke-mst-dsc-after-lid-modeset.patch

cd "$tree"
case $phase in
    prepare)
        sha256sum -c --strict "$assets/before.sha256"
        git apply --check --whitespace=error "$patch"
        git apply --whitespace=error "$patch"
        sha256sum -c --strict "$assets/after.sha256"
        for compiler in gcc clang; do
            for sanitize in 0 1; do
                CC=$compiler UKE_SANITIZE=$sanitize bash "$assets/check-uke-mst-lid.sh" "$tree"
                CC=$compiler UKE_SANITIZE=$sanitize bash "$assets/check-uke-mst-dsc.sh" "$tree"
            done
        done
        ;;
    verify)
        msm=$out/drivers/gpu/drm/msm/msm.ko
        llvm-readelf -h "$msm" | grep -F AArch64
        llvm-nm --defined-only "$msm" > "$assets/msm-lid-symbols.txt"
        for symbol in msm_dp_mst_add_lid_affected msm_dp_mst_allocate_lid_payloads; do
            grep -E "[[:space:]]T[[:space:]]+$symbol\$" "$assets/msm-lid-symbols.txt"
        done
        grep -E '[[:space:]][tT][[:space:]]+msm_dp_lid_modes_work$' "$assets/msm-lid-symbols.txt"
        sha256sum -c --strict "$assets/after.sha256"
        git apply --reverse --check --whitespace=error "$patch"
        git apply --reverse --whitespace=error "$patch"
        sha256sum -c --strict "$assets/before.sha256"
        ;;
    *) exit 2 ;;
esac
