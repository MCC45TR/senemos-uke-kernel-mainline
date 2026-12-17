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
here=$(cd "$(dirname "$0")" && pwd)
source "$here/boot-version.sh"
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
# Re-read the kernel and both ramdisks at the signing boundary. A newer
# shared kernel can have the same Android version but forces its own init.
jq -e '.schema_version==1 and .architecture=="aarch64" and .role=="combined" and
    .evidence_class=="split-v4" and (.release_id|test("^7[.]3[.][0-9]+-uke-local$"))' android-ramdisk.json >/dev/null
for part in boot init_boot vendor_boot;do
    unpack_bootimg --boot_img "$part.img" --out "$part" >"$part.header"
    grep -Eq 'boot image header version: 4$' "$part.header"
done
[[ ! -s boot/ramdisk && ! -s init_boot/kernel ]]
[[ $(digest boot/kernel) == "$(jq -er .kernel_image_sha256 android-ramdisk.json)" ]]
bash "$here/../../../tools/build/verify-image-config.sh" --read-pinned boot/kernel \
    "$(jq -er .kernel_config_sha256 android-ramdisk.json)" >config
grep -Fxq 'CONFIG_CMDLINE=""' config
for flag in BOOT_CONFIG BOOT_CONFIG_FORCE QCOM_UKE_ABL_DT BLK_DEV_INITRD RD_GZIP SECURITY_SELINUX;do
    grep -Fxq "CONFIG_$flag=y" config
done
if grep -Eq '^CONFIG_(CMDLINE_FORCE|INITRAMFS_FORCE|QCOM_UKE_FEDORA_ROOT_SELECTOR)=y$' config;then
    echo 'Incompatible shared kernel in standalone boot image' >&2
    exit 1
fi
cat vendor_boot/vendor_ramdisk00 init_boot/ramdisk |cmp - abl.cpio.gz
gzip -dc init_boot/ramdisk |cpio --quiet -it |cmp - <(echo init)
gzip -dc init_boot/ramdisk |cpio --quiet -i --to-stdout init >init
gzip -dc vendor_boot/vendor_ramdisk00 |cpio --quiet -i --to-stdout first_stage_ramdisk/fstab.qcom >fstab
prefix=lib/modules/$(jq -er .release_id android-ramdisk.json)
bash "$here/early-modules.sh" standalone >early
gzip -dc vendor_boot/vendor_ramdisk00 |cpio --quiet -it >platform.list
grep -E '\.ko(\.zst)?$' platform.list |sort |cmp - <(sed "s|^|$prefix/|" early |sort)
gzip -dc vendor_boot/vendor_ramdisk00 |cpio --quiet -i --to-stdout "$prefix/modules.load" |cmp - early
[[ $(digest init) == "$(jq -er .init_sha256 android-ramdisk.json)" ]]
[[ $(digest fstab) == cc64f4adc5796f1c5f681d69e2fc76f904c1859c8148264f7ae95fce1c642691 ]]
[[ $(digest fstab) == "$(jq -er .fstab_sha256 android-ramdisk.json)" ]]
source "$here/v4-components.sh"
mkdir canonical
penguin_v4_components boot/kernel init_boot/ramdisk vendor_boot/vendor_ramdisk00 vendor_boot canonical
for part in boot init_boot vendor_boot;do cmp "canonical/$part.img" "$part.img";done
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
    if [[ $part == boot ]];then props+=(--prop "com.android.build.boot.security_patch:$penguin_boot_patch");fi
    avbtool add_hash_footer --image "$part.img" --partition_name "$part" --partition_size "$size" \
        --hash_algorithm sha256 --salt "$salt" "${props[@]}" --do_not_append_vbmeta_image \
        --output_vbmeta_image "$part.descriptor"
    [[ $(digest "$part.img") == "$before" ]]
    descriptors+=(--include_descriptors_from_image "$part.descriptor")
done
avbtool make_vbmeta_image "${descriptors[@]}" --flags 0 --output boot-descriptors.img
avbtool verify_image --image boot-descriptors.img
avbtool info_image --image boot-descriptors.img >info
penguin_check_boot_properties info boot
[[ $(grep -c 'Hash descriptor:' info) == 4 ]]
awk '/Partition Name:/ {print $NF}' info|sort|cmp - <(printf '%s\n' boot dtbo init_boot vendor_boot)
mkdir result
sha256sum boot.img init_boot.img vendor_boot.img dtbo.img >result/inputs.sha256
mv boot-descriptors.img result/
(cd result;sha256sum inputs.sha256 boot-descriptors.img >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
