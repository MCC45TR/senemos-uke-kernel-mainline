#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

boot_args=()
if [[ ${1:-} == --first-boot-usb ]]; then
    boot_args=(--cmdline 'bootconfig rdinit=/gbos/first-boot-init')
    shift
fi
if [[ $# != 8 ]]; then
    printf 'Usage: %s [--first-boot-usb] KERNEL_EXPORT MICA_INIT_BOOT UKE_VENDOR_BOOT_REFERENCE UKE_VENDOR_RAMDISK UKE_BOOTCONFIG UKE_VENDOR_CMDLINE UKE_GEOMETRY NEW_OUTPUT\n' "$0" >&2
    exit 64
fi
kernel=$(realpath -e -- "$1")
init_boot=$(realpath -e -- "$2")
reference=$(realpath -e -- "$3")
vendor_ramdisk=$(realpath -e -- "$4")
bootconfig=$(realpath -e -- "$5")
cmdline=$(realpath -e -- "$6")
geometry=$(realpath -e -- "$7")
output=$(realpath -m -- "$8")
[[ ! -e $output && ! -L $output ]]
(cd "$kernel"; sha256sum -c --strict SHA256SUMS)
[[ $(<"$kernel/kernel.release") =~ ^[0-9]+\.[0-9]+\.[0-9]+-googlebookos$ ]]
[[ $(od -An -tx1 -j56 -N4 "$kernel/Image" | tr -d ' \n') == 41524d64 ]]
fdtget "$kernel/sm7675-xiaomi-uke.dtb" / compatible | tr ' ' '\n' | grep -Fx 'xiaomi,uke'
[[ -s $vendor_ramdisk && -s $bootconfig && -s $cmdline ]]

work=$(mktemp -d "${output%/*}/gbos-boot.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work"/{init,reference,boot-readback,vendor-readback,output}
if (( ${#boot_args[@]} )); then
    [[ $(sed -n 's/^CONFIG_INITRAMFS_SOURCE=//p' "$kernel/config") == '""' ]]
    ! grep -Fxq CONFIG_INITRAMFS_FORCE=y "$kernel/config"
    gzip -dc "$vendor_ramdisk" | cpio -it --quiet > "$work/vendor-ramdisk.files"
    for entry in gbos/{first-boot-init,usb-capture,usb-role,busybox,modules/modules.load}; do
        grep -Fxq "$entry" "$work/vendor-ramdisk.files"
    done
    ! grep -Fxq init "$work/vendor-ramdisk.files"
fi
unpack_bootimg --boot_img "$init_boot" --out "$work/init" > "$work/init.info"
grep -Fxq 'boot image header version: 4' "$work/init.info"
[[ -s $work/init/ramdisk && ! -s $work/init/kernel ]]
os_version=$(sed -n 's/^os version: //p' "$work/init.info")
os_patch=$(sed -n 's/^os patch level: //p' "$work/init.info")
[[ $os_version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $os_patch =~ ^[0-9]{4}-(0[1-9]|1[0-2])$ ]]
init_bytes=$(avbtool info_image --image "$init_boot" |
    awk -F ': *' '/^Original image size:/ {split($2,fields," "); print fields[1]}')
[[ $init_bytes =~ ^[1-9][0-9]*$ && $init_bytes -le $(stat -c %s "$init_boot") ]]
head -c "$init_bytes" "$init_boot" > "$work/output/init_boot.img"

unpack_bootimg --boot_img "$reference" --out "$work/reference" --format=mkbootimg -0 > "$work/reference.args"
[[ -s $work/reference/dtb ]]
mapfile -d '' -t reference_args < "$work/reference.args"
declare -A header=()
for ((i=0;i<${#reference_args[@]};i++)); do
    case "${reference_args[i]}" in
        --header_version|--base|--pagesize|--kernel_offset|--ramdisk_offset|--tags_offset|--dtb_offset)
            option=${reference_args[i]}
            header[$option]=${reference_args[i+1]}
            ;;
    esac
done
[[ ${header[--header_version]} == 4 ]]
vendor_args=()
for option in --base --pagesize --kernel_offset --ramdisk_offset --tags_offset --dtb_offset; do
    [[ ${header[$option]} =~ ^(0x[0-9A-Fa-f]+|[0-9]+)$ ]]
    vendor_args+=("$option" "${header[$option]}")
done

mkbootimg --header_version 4 --os_version "$os_version" --os_patch_level "$os_patch-01" \
    "${boot_args[@]}" --kernel "$kernel/Image" --output "$work/output/boot.img"
# Stock ABL selects the board from the vendor DT bundle. Keep its selectors
# and let the native Uke early kernel code adapt the selected FDT.
mkbootimg --header_version 4 "${vendor_args[@]}" --dtb "$work/reference/dtb" \
    --vendor_cmdline "$(<"$cmdline")" --vendor_bootconfig "$bootconfig" \
    --ramdisk_type platform --ramdisk_name '' --vendor_ramdisk_fragment "$vendor_ramdisk" \
    --vendor_boot "$work/output/vendor_boot.img"

unpack_bootimg --boot_img "$work/output/boot.img" --out "$work/boot-readback" > "$work/boot-readback.info"
cmp "$kernel/Image" "$work/boot-readback/kernel"
if (( ${#boot_args[@]} )); then
    grep -Fxq "command line args: ${boot_args[1]}" "$work/boot-readback.info"
fi
unpack_bootimg --boot_img "$work/output/vendor_boot.img" --out "$work/vendor-readback" > "$work/vendor-readback.info"
cmp "$work/reference/dtb" "$work/vendor-readback/dtb"
cmp "$vendor_ramdisk" "$work/vendor-readback/vendor_ramdisk00"
cmp "$bootconfig" "$work/vendor-readback/bootconfig"

for partition in boot init_boot vendor_boot; do
    capacity=$(jq -er --arg a "${partition}_a" --arg b "${partition}_b" '
        select(.product=="uke") |
        [.partitions[$a], .partitions[$b]] |
        select(all(.[]; type=="number" and .==floor and .>0 and .<=2199023255552)) |
        min
    ' "$geometry")
    limit=$(avbtool add_hash_footer --partition_size "$capacity" --calc_max_image_size)
    [[ $limit =~ ^[1-9][0-9]*$ ]]
    bytes=$(stat -c %s "$work/output/$partition.img")
    if (( bytes > limit )); then
        printf '%s exceeds the smaller Uke slot capacity with an AVB footer.\n' "$partition" >&2
        exit 1
    fi
done
(cd "$work/output"; sha256sum boot.img init_boot.img vendor_boot.img > SHA256SUMS)
mv -T -- "$work/output" "$output"
printf 'Verified Uke header-4 boot, init_boot and vendor_boot composition in %s.\n' "$output"
