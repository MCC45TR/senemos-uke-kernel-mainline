#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

[[ $# == 4 ]] || {
    printf 'Usage: %s VERIFIED_KERNEL_EXPORT VERIFIED_STATIC_ARM64_BUSYBOX VERIFIED_UKE_FEDORA_BOOT NEW_OUTPUT_DIR\n' "${0##*/}" >&2
    printf '       %s --embedded VERIFIED_KERNEL_EXPORT VERIFIED_UKE_FEDORA_BOOT NEW_OUTPUT_DIR\n' "${0##*/}" >&2
    exit 64
}
[[ ! -e $4 && ! -L $4 ]]
if [[ $1 == --embedded ]]; then
    artifact=$(realpath -e -- "$2")
else
    artifact=$(realpath -e -- "$1")
    busybox=$(realpath -e -- "$2")
fi
reference=$(realpath -e -- "$3")
output=$(realpath -m -- "$4")
source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d -- "${output%/*}/gbos-ram-probe.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT

mkdir "$work/reference"
unpack_bootimg --boot_img "$reference" --out "$work/reference" > "$work/reference.info"
grep -Fxq 'boot image header version: 4' "$work/reference.info"
grep -Fxq 'ramdisk size: 0' "$work/reference.info"
grep -Fxq 'command line args: senemos.root=userdata' "$work/reference.info"
os_version=$(sed -n 's/^os version: //p' "$work/reference.info")
os_patch=$(sed -n 's/^os patch level: //p' "$work/reference.info")
[[ $os_version =~ ^[1-9][0-9]*\.[0-9]+\.[0-9]+$ && $os_patch =~ ^[0-9]{4}-(0[1-9]|1[0-2])$ ]]

ramdisk_args=()
if [[ $1 == --embedded ]]; then
    (cd "$artifact"; sha256sum -c --strict SHA256SUMS)
    for file in Image config probe-ramdisk.cpio.gz modules.load; do
        [[ -s $artifact/ram-probe/$file && ! -L $artifact/ram-probe/$file ]]
        grep -Fxq "$(cd "$artifact"; sha256sum "ram-probe/$file")" "$artifact/SHA256SUMS"
    done
    for flag in CONFIG_INITRAMFS_FORCE=y CONFIG_CMDLINE_FORCE=y \
        '# CONFIG_QCOM_UKE_FEDORA_ROOT_SELECTOR is not set' '# CONFIG_BOOT_CONFIG is not set'; do
        grep -Fxq "$flag" "$artifact/ram-probe/config"
    done
    image=$artifact/ram-probe/Image
    cmdline=senemos.root=userdata
    ramdisk=/dev/null
    mkdir "$work/result"
    cp "$artifact/ram-probe/"{probe-ramdisk.cpio.gz,modules.load} "$work/result/"
else
    bash "$source_dir/stage-googlebookos-ram-probe.sh" "$artifact" "$busybox" "$work/result"
    image=$artifact/Image
    cmdline='console=tty0 fbcon=nodefer consoleblank=0 bootconfig rdinit=/gbos/init root=/dev/ram0 rootfstype=ramfs ro rootdelay=0 rootwait=2 panic=15 efi=noruntime'
    ramdisk=$work/result/probe-ramdisk.cpio.gz
    ramdisk_args=(--ramdisk "$ramdisk")
fi
mkbootimg --header_version 4 --os_version "$os_version" --os_patch_level "$os_patch-01" \
    --kernel "$image" "${ramdisk_args[@]}" \
    --cmdline "$cmdline" --output "$work/result/googlebookos-uke-ram-probe.img"
mkdir "$work/readback"
unpack_bootimg --boot_img "$work/result/googlebookos-uke-ram-probe.img" --out "$work/readback" > "$work/readback.info"
grep -Fxq 'boot image header version: 4' "$work/readback.info"
grep -Fxq "os version: $os_version" "$work/readback.info"
grep -Fxq "os patch level: $os_patch" "$work/readback.info"
grep -Fxq "command line args: $cmdline" "$work/readback.info"
cmp "$image" "$work/readback/kernel"
cmp "$ramdisk" "$work/readback/ramdisk"
(( $(stat -c %s "$work/result/googlebookos-uke-ram-probe.img") <= 100663296 ))
(cd "$work/result"; sha256sum googlebookos-uke-ram-probe.img probe-ramdisk.cpio.gz modules.load > SHA256SUMS)
mv -nT -- "$work/result" "$output"
[[ ! -d $work/result ]]
