#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host only. Isolate this one-time PID 1 and the local build state from the ROM.
set -Eeuo pipefail
umask 077
[[ $# == 4 && $EUID != 0 && $(uname -m) == x86_64 ]] || {
    echo "Usage: $0 STANDALONE_BUILD QTEE_INPUTS FRESH_DIRECTORY TAG_HEX16" >&2;exit 2
}
pg=$(dirname "$(realpath -e "$0")")
base=$(realpath -e "$1")
input=$(realpath -e "$2")
out=$(realpath -m "$3")
token=$4
[[ $token =~ ^[a-f0-9]{16}$ && $out =~ ^[/A-Za-z0-9._-]+$ &&
   ! -e $out && ! -L $out && $out != "$base/prepared/"* ]]
(cd "$input"
 echo '3bf3a0bbf6102a58c4d8926b302ea58a6ed4ff5c01d3a8e6e07fcc099f85771b  inputs.sha256' |sha256sum -c --strict --quiet -
 sha256sum -c --strict --quiet inputs.sha256)
(cd "$base/prepared"
 [[ -f linux/usr/default_cpio_list && ! -L linux/usr/default_cpio_list ]]
 sha256sum -c --strict --quiet SHA256SUMS
 echo '551375190400cdc29802acaef58bf6d25499c3cf9e4b6bdf332ecd51213804bf  linux/usr/default_cpio_list' |sha256sum -c --strict --quiet -)
(cd "$base/senemos-son"
 sha256sum -c --strict --quiet SHA256SUMS
 grep -Fxq '7.3.9-uke-local' kernel.release
 grep -Fxq 'CONFIG_CMDLINE=""' config
 grep -Fxq 'CONFIG_QCOM_UKE_ABL_DT=y' config
 grep -Fxq 'CONFIG_QCOMTEE=m' config
 grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' config)
mkdir -m700 "$out"
cd "$out"
[[ $(df --output=avail -k . |tail -1) -gt $((48*1024*1024)) ]]
linux=$out/linux
cp -a --reflink=always "$base/prepared/linux" "$linux"
cp "$base/senemos-son/config" ram.config
cp "$base/senemos-derle.sh" .
ln -s "$base/kernel" kernel
ln -s "$base/pc-env" pc-env
ln -s .senemos-arm64/latest senemos-son
printf '%s\n' "$token" >tag
clang++ --target=aarch64-linux-gnu -std=c++17 -fno-stack-protector -fno-exceptions \
    -fno-rtti -ffreestanding -nostdlib -nostdinc -Os -Wall -Werror -fuse-ld=lld \
    -static -Wl,-e,_start -D__EXPORTED_HEADERS__ -DRAM_TAG=\"$token\" \
    -I"$linux/include/uapi" -isystem "$input/bionic/uapi" "$pg/ram-init.cpp" -o init
undefined=$(llvm-nm -u init)
[[ -z $undefined ]]
# The development launcher resets INITRAMFS_SOURCE. Populate only the
# kernel's built-in default list in this private copy, never the shared tree.
cat >linux/usr/default_cpio_list <<LIST
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /sys 0755 0 0
file /init $out/init 0700 0 0
LIST
bash linux/scripts/config --file ram.config --set-str CMDLINE \
    'console=tty0 console=ttyAMA0,115200n8 panic=10 rdinit=/init' \
    -d CMDLINE_FROM_BOOTLOADER -e CMDLINE_FORCE -e INITRAMFS_FORCE -d BOOT_CONFIG \
    -e QCOMTEE -d SCSI_UFS_QCOM -d BLK_DEV_SD -d MMC_BLOCK -d VIRTIO_BLK \
    -d QCOM_UKE_FEDORA_ROOT_SELECTOR
sha256sum init tag ram.config linux/usr/default_cpio_list >inputs.sha256
echo 'Ready for an isolated development --image-only build.'
