#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Prepare an isolated Android boot-v4 source and config. No kernel build here.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 PREPARED_LINUX SENEMOS_ANDROID_CONFIG NEW_DIRECTORY" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../../.." && pwd)
src=$(realpath -e "$1")
seed=$(realpath -e "$2")
out=$(realpath -e "$(dirname "$3")")/$(basename "$3")
patchfile=$repo/kernel/patches/boot/googlebookos/0001-arm64-uke-scope-fedora-root-selector.patch
[[ ! -e $out && ! -L $out && $out != "$src/"* && ! -e $src/.config ]]
[[ $(df --output=avail -B1 "$(dirname "$out")"|tail -1) -gt 34359738368 ]]
for setting in CONFIG_ARM64=y CONFIG_QCOM_UKE_ABL_DT=y CONFIG_CMDLINE_FORCE=y \
    CONFIG_INITRAMFS_FORCE=y CONFIG_MODULE_SIG_FORCE=y CONFIG_BOOT_CONFIG_FORCE=y \
    CONFIG_BLK_DEV_INITRD=y CONFIG_SECURITY_SELINUX=y CONFIG_DM_VERITY_FEC=y;do
    grep -Fxq "$setting" "$seed"
done
while read -r line;do grep -Fxq "$line" "$seed";done <"$repo/kernel/configs/features/uke-android17.config"
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'if [[ -d $work ]];then find "$work" -depth -delete;fi' EXIT
cd "$work"
cp -a --reflink=auto "$src" linux
cp "$seed" base.config
patch --batch --forward --fuzz=0 --no-backup-if-mismatch -p1 -d linux <"$patchfile"
cp base.config android.config
# The bootloader supplies the verified Android command line, init_boot
# and vendor_boot. Only this dedicated image admits an external initrd.
bash linux/scripts/config --file android.config --set-str CMDLINE '' \
    -d CMDLINE_FORCE -e CMDLINE_FROM_BOOTLOADER -d INITRAMFS_FORCE
grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' android.config
for setting in 'CONFIG_CMDLINE=""' '# CONFIG_CMDLINE_FORCE is not set' \
    'CONFIG_CMDLINE_FROM_BOOTLOADER=y' '# CONFIG_INITRAMFS_FORCE is not set';do
    grep -Fxq "$setting" android.config
done
cmp "$seed" base.config
sha256sum base.config android.config linux/Makefile linux/arch/arm64/{Kconfig,kernel/uke-abl.c} >SHA256SUMS
cd /
mv -nT "$work" "$out"
[[ ! -e $work ]]
