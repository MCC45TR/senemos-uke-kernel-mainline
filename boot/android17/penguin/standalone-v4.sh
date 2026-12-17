#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Local, unsigned components only. No device access or signing keys.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 9 ]] || {
    echo "Usage: $0 GEN_INIT_CPIO INSPECTOR DEV MODULES PRODUCT FSTAB UKE_VENDOR_BOOT GEOMETRY NEW_OUTPUT" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
dev=$(realpath -e "$3")
ref=$(realpath -e "$7")
geometry=$(realpath -e "$8")
out=$(realpath -e "$(dirname "$9")")/$(basename "$9")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
bash "$here/first-stage.sh" --split-v4 "${@:1:6}" "$work/split"
cd "$work"
mkdir result
unpack_bootimg --boot_img "$ref" --out board >board.info
# Uke's early FDT code consumes the device selected by ABL from this bundle.
# Pin the six board settings separately. No donor cmdline, identity or init.
source "$here/v4-components.sh"
penguin_v4_components "$dev/Image" split/generic.cpio.gz split/platform.cpio.gz board result
for part in boot init_boot vendor_boot;do
    capacity=$(jq -er --arg p "$part" '
        select(.product=="uke") | .partitions | [.[$p+"_a"],.[$p+"_b"]] |
        select(all(.[];type=="number" and .==floor and .>0 and .<=100663296)) | min' "$geometry")
    limit=$(avbtool add_hash_footer --partition_size "$capacity" --calc_max_image_size)
    bytes=$(stat -c%s "result/$part.img")
    [[ $limit =~ ^[1-9][0-9]*$ ]] && (( bytes > 0 && bytes <= limit )) || exit 1
    printf '%s %d bytes, limit %d before AVB\n' "$part" "$bytes" "$limit"
    unpack_bootimg --boot_img "result/$part.img" --out "$part" >"$part.info"
    grep -Eq 'boot image header version: 4$' "$part.info"
done
cmp "$dev/Image" boot/kernel
[[ ! -s boot/ramdisk && ! -s init_boot/kernel ]]
cmp split/generic.cpio.gz init_boot/ramdisk
cmp split/platform.cpio.gz vendor_boot/vendor_ramdisk00
cmp board/dtb vendor_boot/dtb
cmp board/bootconfig vendor_boot/bootconfig
grep -Fxq 'vendor command line args: bootconfig' vendor_boot.info
cat vendor_boot/vendor_ramdisk00 init_boot/ramdisk >result/abl.cpio.gz
gzip -t result/abl.cpio.gz
cp split/android-ramdisk.json result/
(cd result;sha256sum boot.img init_boot.img vendor_boot.img abl.cpio.gz android-ramdisk.json >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
