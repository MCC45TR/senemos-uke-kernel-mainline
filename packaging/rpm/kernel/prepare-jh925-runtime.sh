#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 4 ]]
phase=$1
tree=$(realpath -e -- "$2")
out=$(realpath -m -- "$3")
assets=$(realpath -e -- "$4")
patches=(0002-drm-msm-reassign-uke-dsc-on-modeset.patch
         0001-drm-msm-split-uke-dsc-pps-stream-banks.patch
         0001-ucsi-gate-uke-pd-power-properties.patch
         0003-drm-msm-admit-uke-mst-dsc-trial-and-cec.patch
         0001-uke-enable-dp-aux-cec-in-resolved-config.patch)

cd "$tree"
case $phase in
    prepare)
        sha256sum -c --strict "$assets/before.sha256"
        for patch in "${patches[@]}"; do
            git apply --check --whitespace=error "$assets/$patch"
            git apply --whitespace=error "$assets/$patch"
        done
        sha256sum -c --strict "$assets/after.sha256"
        for compiler in gcc clang; do
            for sanitize in 0 1; do
                for check in check-uke-dock-handoff check-uke-dp-pps-banks check-uke-mst-dsc; do
                    CC=$compiler UKE_SANITIZE=$sanitize bash "$assets/$check.sh" "$tree"
                done
            done
        done
        ;;
    verify)
        bash "$assets/project-jh925-cec.sh" "$out/.config" > "$assets/cec-legacy.config"
        msm=$out/drivers/gpu/drm/msm/msm.ko
        cec=$out/drivers/gpu/drm/display/drm_display_helper.ko
        for object in "$msm" "$cec" "$out/drivers/gpu/drm/msm/dp/dp_mst_drm.o" \
            "$out/drivers/usb/typec/ucsi/psy.o"; do
            llvm-readelf -h "$object" | grep -F AArch64
        done
        llvm-nm "$msm" > "$assets/msm-symbols.txt"
        llvm-nm --defined-only "$cec" > "$assets/cec-symbols.txt"
        grep -E '[[:space:]]T[[:space:]]+msm_dp_mst_get_dsc_config$' "$assets/msm-symbols.txt"
        grep -E '[[:space:]]U[[:space:]]+drm_dp_cec_attach$' "$assets/msm-symbols.txt"
        grep -E '[[:space:]]T[[:space:]]+drm_dp_cec_attach$' "$assets/cec-symbols.txt"
        sha256sum -c --strict "$assets/after.sha256"
        for ((index=${#patches[@]}-1; index>=0; index--)); do
            git apply --reverse --check --whitespace=error "$assets/${patches[index]}"
            git apply --reverse --whitespace=error "$assets/${patches[index]}"
        done
        sha256sum -c --strict "$assets/before.sha256"
        ;;
    *) exit 2 ;;
esac
