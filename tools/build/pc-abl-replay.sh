#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# PC only. Compile the prepared arm64 boot path against its own libfdt.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 || ( $# == 7 && $7 == --baseline-38 ) ]] || {
    echo "Usage: $0 prepared-source config vendor.dtb board.dtbo live.tsv release [--baseline-38]" >&2
    exit 2
}
release=$6
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+-unstable$ ]]
baseline=0
if [[ ${7:-} == --baseline-38 ]]; then baseline=1; fi
here=$(dirname "$(realpath -e "$0")")
root=$(realpath -e "$1")
config=$(realpath -e "$2")
for flag in QCOM_UKE_ABL_DT BOOT_CONFIG; do grep -Fxq "CONFIG_$flag=y" "$config"; done
base=$(realpath -e "$3")
overlay=$(realpath -e "$4")
live=$(realpath -e "$5")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
for path in "$base" "$overlay" "$live" "$config"; do
    [[ -f $path && $(stat -c %s "$path") -le 2097152 ]]
done
# Verify and consume the same copies, even when the input directory changes.
cp -- "$base" base.dtb
cp -- "$overlay" board.dtbo
base=$tmp/base.dtb
overlay=$tmp/board.dtbo
profiles_seen=$(bash "$here/pc-abl-pair.sh" "$base" "$overlay")
printf 'OEM pair %s\n' "$profiles_seen" >&2
arch=$root/arch/arm64/kernel
fdt=$root/scripts/dtc/libfdt
mkdir linux asm generated
ln -s "$root/include/dt-bindings" .
for h in linux/{cache,init,kernel,libfdt,sizes,elfnote,bootconfig,of,string} asm/{memory,processor,setup}; do
    : >"$h.h"
done
awk -F= '/^CONFIG_[A-Z0-9_]+=y$/ {print "#define " $1 " 1"}
         /^CONFIG_[A-Z0-9_]+=m$/ {print "#define " $1 "_MODULE 1"}' "$config" >generated/autoconf.h
cp "$root/include/linux/kconfig.h" linux/
# Validate the real SMMU tables when replaying sources with the camera extension.
profiles=$root/drivers/iommu/arm/arm-smmu/uke-camss-smmu.c
if [[ -f $profiles ]] && grep -q 'struct uke_camera_master {' "$profiles"; then
    sed '/^static bool qcom_uke_rt_cdm_legacy_disabled(/,$d' "$profiles" >camera-profiles.h
    echo '#define UKE_CAMERA_PROFILES 1' >>generated/autoconf.h
fi
cc -std=gnu11 -O2 -Wall -Werror -I. -I"$arch" -I"$fdt" "$here/pc-abl-replay.c" \
    "$fdt"/{fdt,fdt_ro,fdt_rw,fdt_sw,fdt_wip,fdt_addresses,fdt_check,fdt_overlay,fdt_empty_tree,fdt_strerror}.c -o check
./check "$base" "$overlay" "$live" >graph
awk -v release="$release" -v baseline="$baseline" -f "$here/pc-abl-compare.awk" \
    "$here/pc-abl-drivers.tsv" graph "$live" >report
if (( baseline )); then
    bash "$here/test-pc-abl.sh" graph "$live" >&2
else
    bash "$here/test-pc-abl.sh" graph "$live" "$release" >&2
fi
printf 'path\tstock_compatible\tstock_status\tearly_status\tprepared_compatible\tprepared_status\tlive_compatible\tlive_status\tbus_driver\tcomparison\n'
sort -t $'\t' -k1,1 report
