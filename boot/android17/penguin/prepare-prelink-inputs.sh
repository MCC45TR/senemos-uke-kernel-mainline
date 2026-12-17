#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Check an approved signed child against real, raw framework images.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 6 ]] || {
    echo "Usage: $0 PRODUCT_OUT INIT_SHA256 FSTAB SIGNED_CHILD CHILD_SHA256 NEW_INPUTS" >&2
    exit 2
}
product=$(realpath -e "$1")
out=$(realpath -e "$(dirname "$6")")/$(basename "$6")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "${out}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum <"$1" |cut -d' ' -f1; }
copy_checked() {
    [[ -s $1 && -f $1 && ! -L $1 && $(stat -c%s "$1") -le $2 && $3 =~ ^[a-f0-9]{64}$ ]]
    install -m600 "$1" "$work/$4"
    [[ $(digest "$work/$4") == "$3" ]] || { echo "Unexpected $4 digest" >&2;exit 1; }
}
copy_checked "$product/ramdisk/init" 33554432 "$2" init
copy_checked "$3" 65536 cc64f4adc5796f1c5f681d69e2fc76f904c1859c8148264f7ae95fce1c642691 fstab.qcom
copy_checked "$4" 8192 "$5" vbmeta_system.img
cd "$work"
file init |grep -q 'ARM aarch64.*statically linked.*Android 37'
avbtool info_image --image vbmeta_system.img >info
grep -Eq '^Algorithm: +SHA256_RSA(2048|4096)$' info
awk '/Flags:/ {if ($NF!="0") exit 1; flags++}
     /descriptor:/ && !/Hashtree descriptor:/ {exit 1}
     /Hash Algorithm:/ {if ($NF!="sha256") exit 1; hashes++}
     END {if(flags!=4 || hashes!=3)exit 1}' info
awk '/Partition Name:/ {print $NF}' info |sort |cmp - <(printf '%s\n' product system system_ext)
for part in product system system_ext;do
    img=$product/$part.img
    [[ -s $img && -f $img && ! -L $img ]]
    [[ $(od -An -N4 -tx4 "$img" |tr -d ' ') != ed26ff3a ]]
    ln -s "$img" "$part.img"
done
avbtool verify_image --image vbmeta_system.img
debugfs -R 'cat /system/build.prop' system.img >props 2>debugfs.log
for prop in ro.product.system.device=uke ro.build.version.sdk=37 ro.build.version.release=17;do
    grep -Fxq "$prop" props
done
debugfs -R 'cat /system/bin/init' system.img 2>>debugfs.log |cmp - "$product/system/bin/init"
mkdir result
mv init fstab.qcom vbmeta_system.img result/
(cd result;sha256sum init fstab.qcom vbmeta_system.img >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
digest "$out/SHA256SUMS"
