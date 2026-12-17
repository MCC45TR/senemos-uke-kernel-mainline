#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Update a previously prepared PenguinOS kernel recipe for a new ROM build.
# Publish only a replacement Source644 and a narrow spec patch on the PC.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 ]] || {
    echo "Usage: $0 RPM_TOPDIR PRODUCT_OUT PRELINK INPUT_PIN NEW_DIR" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../.." && pwd)
top=$(realpath -e "$1")
product=$(realpath -e "$2")
inputs=$(realpath -e "$3")
out=$(realpath -e "$(dirname "$5")")/$(basename "$5")
[[ ! -e $out && ! -L $out && $4 =~ ^[0-9a-f]{64}$ ]]
spec=senemos-uke-linux-kernel-mainline-dev.spec
archive=uke-shared-penguin-inputs.tar.xz
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
[[ $(digest "$inputs/SHA256SUMS") == "$4" ]]
bash "$repo/boot/android17/penguin/prepare-prelink-inputs.sh" "$product" "$(digest "$inputs/init")" \
    "$inputs/fstab.qcom" "$inputs/vbmeta_system.img" "$(digest "$inputs/vbmeta_system.img")" rom
[[ $(digest rom/SHA256SUMS) == "$4" ]]
child=$(digest rom/vbmeta_system.img)
chmod 644 rom/{SHA256SUMS,init,fstab.qcom,vbmeta_system.img}
mkdir result SPECS
cp "$top/SPECS/$spec" "SPECS/$spec"
old=$(digest "$top/SOURCES/$archive")
original=SPECS/$spec
[[ $(grep -Fxc "Source644: $archive" "$original") == 1 ]]
[[ $(grep -Fxc "echo $old %{SOURCE644} | sha256sum -c --strict --quiet" "$original") == 1 ]]
binding='UKE_PENGUIN_INPUT_SHA256=[0-9a-f]{64} UKE_SHARED_ANDROID_VBMETA_SHA256=[0-9a-f]{64}'
[[ $(grep -Eo "$binding" "$original" |wc -l) == 1 ]]
[[ $(grep -Fc UKE_PENGUIN_INPUT_SHA256= "$original") == 1 ]]
[[ $(grep -Fc UKE_SHARED_ANDROID_VBMETA_SHA256= "$original") == 1 ]]
tar --sort=name --format=gnu --mtime=@0 --owner=0 --group=0 --numeric-owner -C rom -cf - . |
    xz -T1 -6 >"result/$archive"
pin=$(digest "result/$archive")
[[ $pin != "$old" ]] || { echo "Source644 already matches this ROM" >&2; exit 1; }
sed -E -e "/^echo $old %\{SOURCE644\}/s/$old/$pin/" \
    -e "s/$binding/UKE_PENGUIN_INPUT_SHA256=$4 UKE_SHARED_ANDROID_VBMETA_SHA256=$child/" \
    "$original" >updated.spec
grep -Fxq "echo $pin %{SOURCE644} | sha256sum -c --strict --quiet" updated.spec
diff -u --label "a/$original" --label "b/$original" "$original" updated.spec \
    >result/dualboot-inputs.patch || [[ $? == 1 ]]
git apply --check result/dualboot-inputs.patch
(cd result;sha256sum "$archive" dualboot-inputs.patch >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
