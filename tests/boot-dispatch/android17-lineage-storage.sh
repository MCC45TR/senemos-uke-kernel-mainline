#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host fixtures only. Never mount an image or run the copied init inputs.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 || $# == 3 ]] || { echo "Usage: $0 PROBED_ANDROID_ROOT XIAOMI_VENDOR_ROOT [FIRMWARE]" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")/../../boot/android17/lineage" && pwd)
tool=$here/../../initramfs/android/android17-storage.sh
common=$(realpath -e "$1/device/xiaomi/sm8635-common")
vendor=$(realpath -e "$2/sm8635-common")
firmware=
if [[ $# == 3 ]];then firmware=$(realpath -e "$3");fi
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
mkdir -p .repo device/{uke,xiaomi/sm8635-common} vendor/xiaomi/sm8635-common
cp "$common"/{fstab.qcom,charger_fstab.qti} device/xiaomi/sm8635-common/
dest=vendor/xiaomi/sm8635-common
makefile=sm8635-common-vendor.mk
cp "$vendor/$makefile" "$dest/"
awk '$1 ~ /:.*[.](rc|sh)$/ {split($1,a,":");print a[1]}' "$dest/$makefile" |
    sort -u > scripts
[[ $(wc -l < scripts) == 96 ]]
echo "$dest/proprietary/vendor/etc/charger_fw_fstab.qti" >> scripts
while read -r file; do
    [[ $file == "$dest/proprietary/"* && $file != *..* ]]
    install -Dm600 "$vendor/${file#"$dest/"}" "$file"
done < scripts
reject() {
    if "$@" > log 2>&1; then echo "Unexpected success for $1" >&2; exit 1; fi
}
ready=device/uke/senemos-storage
unchanged=$dest/proprietary/vendor/etc/init/dataadpl.rc
cp "$unchanged" original
echo '#' >> "$unchanged"
reject bash "$here/storage.sh"
grep -q 'Unexpected vendor init inventory' log
[[ ! -e $ready ]]
cp original "$unchanged"
bash "$here/storage.sh"
bash "$here/storage.sh"
cmp "$ready/first_stage_ramdisk/fstab.qcom" "$ready/vendor/etc/fstab.qcom"
cmp "$ready/vendor/etc/charger_fw_fstab.qti" "$common/charger_fstab.qti"
if grep -q formattable "$ready/vendor/etc/fstab.qcom"; then exit 1; fi
grep -Eq '/mnt/vendor/persist[[:space:]]+ext4[[:space:]]+ro,noload,' "$ready/vendor/etc/fstab.qcom"
# Check the full service declarations and imports.
while read -r path; do
    for side in "$dest/proprietary" "$ready"; do
        awk '$1=="service" || $1=="import" {print}' "$side/$path" > "$(basename "$side").services"
    done
    cmp proprietary.services senemos-storage.services
done < <(jq -r '.second_stage.product | keys[]' "$here/storage.json")
cp -r --preserve=mode "$ready"/{vendor,odm} .
echo '# local' >> "$ready/vendor/etc/fstab.qcom"
reject bash "$here/storage.sh"
grep -Fxq '# local' "$ready/vendor/etc/fstab.qcom"

digest() { sha256sum < "$1" | cut -d' ' -f1; }
image() {
    local part=$1 file
    truncate -s 0 "$part.img"
    truncate -s 16M "$part.img"
    mkfs.ext4 -q -F -d "$part" "$part.img"
    find "$part" -type f -printf '/%P\n' | while read -r file; do
        printf 'sif %s uid 0\nsif %s gid 0\n' "$file" "$file"
    done > edit
    if [[ $part == vendor && -f vendor/bin/vendor_modprobe.sh ]];then
        printf 'u:object_r:vendor_modinstall-sh_exec:s0\0' >label
        printf '%s\n' 'sif /bin/vendor_modprobe.sh gid 2000' \
            'ea_set -f label /bin/vendor_modprobe.sh security.selinux' >>edit
    fi
    if [[ $part == vendor && -d vendor/firmware ]];then
        printf 'u:object_r:vendor_uke_display_fw:s0\0' >fwlabel
        find vendor/firmware -type f -printf 'ea_set -f fwlabel /firmware/%P security.selinux\n' >>edit
    fi
    debugfs -w -f edit "$part.img" > fs.log 2>&1
}
lock() {
    jq --arg v "$(digest vendor.img)" --arg o "$(digest odm.img)" \
        '.logical_partitions={vendor:$v,odm:$o}' "$here/storage.json" > trial
}
image vendor
image odm
lock
bash "$tool" verify-images trial "$(digest trial)" . proof
jq -e '(.init_sha256|length)==10' proof/vendor-storage.json >/dev/null
target=odm/etc/init/init.awinic.rc
if [[ -n $firmware ]];then
    penguin=$here/../penguin/verify-storage.sh
    mkdir prepared
    bash "$here/../penguin/display-firmware.sh" stage "$firmware" "$ready" prepared
    cp -r --preserve=mode prepared/vendor/. vendor/
    # Exercise the storage check's byte comparison. The separate QTEE
    # image test uses the actual composer from the PenguinOS build.
    composer=vendor/apex/com.android.hardware.graphics.composer.drm_hwcomposer.apex
    mkdir -p vendor/apex
    printf 'storage test only\n' >"$composer"
    image vendor
    reject bash "$penguin" .
    install -Dm755 "$here/../penguin/vendor_modprobe.sh" vendor/bin/vendor_modprobe.sh
    echo '# changed' >>vendor/bin/vendor_modprobe.sh
    image vendor
    reject bash "$penguin" .
    install -m755 "$here/../penguin/vendor_modprobe.sh" vendor/bin/vendor_modprobe.sh
    image vendor
    path=/firmware/qcom/gen71100_gmu.bin
    debugfs -w -R "ea_rm $path security.selinux" vendor.img >fs.log 2>&1
    reject bash "$penguin" .
    echo X >>"vendor$path"
    image vendor
    reject bash "$penguin" .
    cp "prepared/vendor$path" "vendor$path"
    rc=vendor/etc/init/hw/init.qti.kernel.rc
    cp "$ready/$rc" "$rc"
    image vendor
    reject bash "$penguin" .
    grep -Fq 'Unexpected digest for init.qti.kernel.rc' log
    cp "prepared/$rc" "$rc"
    image vendor
    echo changed >>"$composer"
    reject bash "$penguin" .
    printf 'storage test only\n' >"$composer"
    bash "$penguin" . > raw.json
    jq -e --arg v "$(digest vendor.img)" --arg o "$(digest odm.img)" '
        .vendor_sha256==$v and .odm_sha256==$o and
        .build_files_sha256=={"vendor.img":$v,"odm.img":$o}' raw.json >/dev/null
    img2simg vendor.img sparse.img
    mv sparse.img vendor.img
    bash "$penguin" . > sparse.json
    jq -e --arg v "$(digest vendor.img)" --slurpfile raw raw.json '
        .build_files_sha256["vendor.img"]==$v and .vendor_sha256!=$v and
        .fstab_sha256==$raw[0].fstab_sha256 and .init_sha256==$raw[0].init_sha256' sparse.json >/dev/null
    cp vendor/etc/fstab.qcom odm/etc/fstab.qcom
    image odm
    reject bash "$penguin" .
    grep -q 'Unexpected odm fstab selection' log
    rm odm/etc/fstab.qcom
    echo 'on fs' >> "$target"
    echo '    mount ext4 /dev/block/bootdevice/by-name/rescue /mnt/rescue noatime' >> "$target"
    image odm
    reject bash "$penguin" .
    grep -q 'Unexpected digest for init.awinic.rc' log
    cp "$ready/$rc" "$rc"
    echo 'PASS PenguinOS raw and sparse vendor images, firmware, labels, kernel init and loader checks'
else
    echo 'on fs' >> "$target"
    echo '    mount ext4 /dev/block/bootdevice/by-name/rescue /mnt/rescue noatime' >> "$target"
    image odm
fi
image vendor
lock
reject bash "$tool" verify-images trial "$(digest trial)" . denied
grep -q 'Unexpected digest for init.awinic.rc' log
jq --arg key "$target" --arg hash "$(digest "$target")" '.second_stage.product[$key]=$hash' trial > changed
reject bash "$tool" verify-images changed "$(digest changed)" . denied
grep -q 'Unexpected vendor init storage commands' log
[[ ! -e denied ]]
echo 'PASS Lineage storage inventory, repeat staging, vendor and ODM reads and rejection tests'
