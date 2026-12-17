#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline AVB descriptors, not a signed root or a flash bundle.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 ]] || {
    echo "Usage: $0 V4_DIR V4_RECEIPT_SHA256 UKE_DTBO GEOMETRY NEW_OUTPUT" >&2
    exit 2
}
v4=$(realpath -e "$1")
pin=$2
dtbo=$(realpath -e "$3")
geometry=$(realpath -e "$4")
out=$(realpath -e "$(dirname "$5")")/$(basename "$5")
[[ ! -e $out && ! -L $out && $pin =~ ^[0-9a-f]{64}$ ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" |cut -d' ' -f1; }
[[ $(digest "$v4/SHA256SUMS") == "$pin" ]]
cp --reflink=auto "$v4"/{boot.img,init_boot.img,vendor_boot.img,abl.cpio.gz,android-ramdisk.json} .
sha256sum boot.img init_boot.img vendor_boot.img abl.cpio.gz android-ramdisk.json >receipt
[[ $(digest receipt) == "$pin" ]]
# Original Uke overlay table, limited to the DT table header's total_size.
[[ $(stat -c%s "$dtbo") == 591761 ]]
cp "$dtbo" dtbo.img
[[ $(digest dtbo.img) == 74958f51ed384f86e542fefe42c2252c4f309339df5c0850287e983db89fcfda ]]
jq -e '.evidence_class=="split-v4"' android-ramdisk.json >/dev/null
descriptors=()
for part in boot init_boot vendor_boot dtbo;do
    size=$(jq -er --arg p "$part" '
        select(.product=="uke")|.partitions|[.[$p+"_a"],.[$p+"_b"]]|
        select(all(.[];type=="number" and .==floor and .>0 and .<=100663296))|min' "$geometry")
    before=$(digest "$part.img")
    # Domain separate each salt. No build fingerprint or security patch
    # level can be inferred from a donor boot image.
    salt=$(printf 'uke/penguin/v4/%s/%s' "$part" "$before" |sha256sum|cut -d' ' -f1)
    props=()
    if [[ $part != dtbo ]];then props=(--prop "com.android.build.$part.os_version:17");fi
    avbtool add_hash_footer --image "$part.img" --partition_name "$part" --partition_size "$size" \
        --hash_algorithm sha256 --salt "$salt" "${props[@]}" --do_not_append_vbmeta_image \
        --output_vbmeta_image "$part.descriptor"
    [[ $(digest "$part.img") == "$before" ]]
    descriptors+=(--include_descriptors_from_image "$part.descriptor")
done
avbtool make_vbmeta_image "${descriptors[@]}" --flags 0 --output boot-descriptors.img
avbtool verify_image --image boot-descriptors.img
avbtool info_image --image boot-descriptors.img >info
[[ $(grep -c 'Hash descriptor:' info) == 4 ]]
awk '/Partition Name:/ {print $NF}' info|sort|cmp - <(printf '%s\n' boot dtbo init_boot vendor_boot)
mkdir result
sha256sum boot.img init_boot.img vendor_boot.img dtbo.img >result/inputs.sha256
mv boot-descriptors.img result/
(cd result;sha256sum inputs.sha256 boot-descriptors.img >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
