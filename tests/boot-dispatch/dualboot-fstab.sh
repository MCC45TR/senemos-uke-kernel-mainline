#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect a real CPIO with a static ARM64 ELF, never mount a filesystem.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: ${0##*/} GEN_INIT_CPIO DISPATCHER STATIC_ARM64_ELF" >&2; exit 2; }
generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
ln -s "$init" init
cat > input.list <<'LIST'
file /init init 0750 0 0
dir /first_stage_ramdisk 0755 0 0
file /first_stage_ramdisk/fstab.qcom fstab 0644 0 0
LIST
printf 'AVB0' > vbmeta
truncate -s 8192 vbmeta
cat > reference <<'FSTAB'
# formattable is forbidden in active entries
system /system erofs ro wait,logical,slotselect,first_stage_mount,avb=vbmeta_system
vendor /vendor erofs ro wait,logical,slotselect,first_stage_mount,avb=vbmeta
product /product ext4 ro wait,logical,slotselect,first_stage_mount,avb=vbmeta_system
/dev/block/by-name/metadata /metadata f2fs noatime wait,check,first_stage_mount
/dev/block/bootdevice/by-name/userdata /data f2fs noatime,inlinecrypt wait,latemount,fileencryption=aes-256-xts:aes-256-cts:v2+inlinecrypt_optimized+wrappedkey_v0,keydirectory=/metadata/vold/metadata_encryption,metadata_encryption=aes-256-xts:wrappedkey_v0
/dev/block/bootdevice/by-name/persist /mnt/vendor/persist ext4 ro,noload wait
FSTAB
pack() {
    "$generator" -t 0 input.list | gzip -n -1 > payload.gz
    printf 'uke-android-first-stage 1\n7.3.8-38-unstable\n%s %s %s\n8192 %s\n' \
        "$(stat -c %s payload.gz)" "$(gzip -dc payload.gz | wc -c)" \
        "$(sha256sum < payload.gz | cut -d' ' -f1)" "$(sha256sum < vbmeta | cut -d' ' -f1)" > manifest
}
strict=("$dispatcher" --verify-dualboot-android manifest payload.gz vbmeta)
cp reference fstab
pack
"${strict[@]}"
reject() {
    sed "$1" reference > fstab
    pack
    "$dispatcher" --verify-systemd-android manifest payload.gz vbmeta
    if "${strict[@]}" 2>err; then echo "Accepted $1" >&2; exit 1; fi
    grep -q 'dual-boot fstab' err
}
reject '/\/data /s/$/,formattable/'
reject '/\/metadata /s/$/,formattable/'
reject '/\/data /d'
reject '/\/metadata /p'
reject '/\/metadata /s/$/,slotselect/'
reject '/\/data /s/$/,logical/'
reject '/\/data /s/$/,nofail/'
reject '/^system /s/$/,slotselect_other/'
reject 's|/userdata |/linux |'
reject 's|/userdata |/super |'
reject 's|/metadata |/metadata_backup |'
reject 's|,inlinecrypt | |'
reject 's|+wrappedkey_v0,|,|'
reject 's|metadata_encryption=aes-256-xts:wrappedkey_v0|metadata_encryption=aes-256-xts|'
reject '/\/data /s/$/,fileencryption=none/'
reject 's|ro,noload|rw|'
reject 's|ro,noload|ro|'
reject '/persist /s/$/,check/'
reject 's|avb=vbmeta_system|avb=vbmeta|'
reject '/^vendor /d'
reject 's|slotselect,||'
reject 's|/product ext4 ro|/product ext4 rw|'
reject '$a/dev/block/by-name/uke_boot_state /scratch ext4 rw wait'
reject '$a/dev/block/by-name/userdata /other f2fs rw wait'
reject '/^system /s/$/,avb_keys=\/avb\/other/'
reject '/\/metadata /s/$/,latemount/'
reject '/\/data /s/$/,first_stage_mount/'
reject '/\/data /s/$/,recoveryonly/'
reject 's|ro,noload|ro,noload,remount|'
reject '$a/dev/block/sda99 /scratch ext4 rw wait'
reject '$a/dev/block/by-name/super /misc emmc defaults defaults'
reject '$a/dev/block/by-name/boot /recovery emmc defaults slotselect,avb=vbmeta,first_stage_mount'
reject '$a/dev/block/by-name/modem /vendor/firmware_mnt vfat rw wait,slotselect'
reject '$a/dev/block/by-name/metadata_a /scratch f2fs rw wait'
reject '$a/dev/block/by-name/spunvm /mnt/vendor/qmcs vfat nosuid,nodev wait,check'
reject '$a/dev/block/by-name/unknown /storage/usbotg vfat nosuid,nodev wait,voldmanaged=usbotg:auto'
if [[ -n ${UKE_DONOR_FSTAB:-} ]]; then
    # The read-only compatibility input contains formattable entries.
    cp -- "$UKE_DONOR_FSTAB" fstab
    pack
    "$dispatcher" --verify-systemd-android manifest payload.gz vbmeta
    if "${strict[@]}" 2>err; then exit 1; fi
    grep -q 'dual-boot fstab' err
fi
printf '%s\n' 'Dual-boot fstab admission and compatibility inspection passed.'
