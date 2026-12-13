#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Build the native Fedora rescue Image and its readback evidence for the signer.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# == 13 || ( $# == 14 && ${14} == --fedora-usb-rescue ) ]] || {
    echo "Usage: ${0##*/} PREPARED_LINUX_TREE DEDICATED_BUILD_OUTPUT VERIFIED_KERNEL_INPUTS KERNEL_INPUTS_SHA256 ENTRY_TREE ENTRY_SHA256 FEDORA_RUNTIME_ROOT RUNTIME_INVENTORY RUNTIME_SHA256 SOURCE_DATE_EPOCH JOBS APPLIED_SOURCE_SHA256 NEW_OUTPUT [--fedora-usb-rescue]" >&2
    exit 2
}
[[ $(uname -m) == aarch64 && $4 =~ ^[0-9a-f]{64}$ && $6 =~ ^[0-9a-f]{64}$ &&
    $9 =~ ^[0-9a-f]{64}$ && ${10} =~ ^[0-9]{1,10}$ && ${11} =~ ^[1-9][0-9]*$ &&
    ${12} =~ ^[0-9a-f]{64}$ && ! -e ${13} && ! -L ${13} ]]
export SOURCE_DATE_EPOCH=$((10#${10}))
((SOURCE_DATE_EPOCH <= 4294967295))
KBUILD_BUILD_TIMESTAMP=$(date -u -d "@$SOURCE_DATE_EPOCH" '+%Y-%m-%d %H:%M:%S UTC')
export KBUILD_BUILD_TIMESTAMP
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
tree=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
inputs=$(realpath -e -- "$3")
entry=$(realpath -e -- "$5")
runtime=$(realpath -e -- "$7")
output=$(realpath -m -- "${13}")
layout=fedora-standalone-rescue-v1
archive_profile=()
if [[ ${14:-} == --fedora-usb-rescue ]]; then
    layout=fedora-standalone-usb-rescue-v1
    archive_profile=(--fedora-usb-rescue)
fi
receipt=$inputs/kernel-inputs.json
inventory=$inputs/kernel-inputs.sha256
for directory in "$tree" "$build" "$inputs" "$entry" "$runtime"; do
    [[ $directory != / && -d $directory && $output != "$directory/"* ]]
done
[[ $tree != "$build" && -f $receipt && ! -L $receipt && -f $inventory && ! -L $inventory ]]
[[ $build != "$tree/"* && $tree != "$build/"* ]]
printf '%s  %s\n' "$4" "$receipt" | sha256sum -c --strict --quiet
read -r release source inventory_hash certificate_hash < <(
    jq -er '
        select(.schema_version==1 and .architecture=="aarch64") |
        select(.kernel_release|test("^[1-9][0-9]*[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) |
        select(.kernel_source_commit|test("^[0-9a-f]{40}$")) |
        select(.core_payload_sha256|test("^[0-9a-f]{64}$")) |
        select(.module_certificate_sha256|test("^[0-9a-f]{64}$")) |
        [.kernel_release,.kernel_source_commit,.core_payload_sha256,.module_certificate_sha256] | @tsv
    ' "$receipt"
)
printf '%s  %s\n' "$inventory_hash" "$inventory" | sha256sum -c --strict --quiet
modules=usr/lib/modules/$release
package=usr/share/senemos/uke/$release
updates=usr/lib/senemos/kernel-updates/$release
certificate=$inputs/$package/module-signing.x509
(
    cd -- "$inputs"
    awk '
        NF != 2 || length($1) != 64 || $1 !~ /^[0-9a-f]+$/ ||
            $2 !~ /^usr\/[A-Za-z0-9_.\/-]+$/ || $2 ~ /(^|\/)\.\.?($|\/)/ { exit 1 }
        { if (seen[$2]++) exit 1 }
        END { if (NR < 1) exit 1 }
    ' kernel-inputs.sha256
    sha256sum -c --strict --quiet kernel-inputs.sha256
)
[[ $(bash "$here/hash-applied-linux-tree.sh" "$tree") == "${12}" ]]

preparing=$build/.fedora-rescue-preparing
if [[ ! -e $build/.config && ! -L $build/.config ]]; then
    for directory in "$inputs" "$entry" "$runtime"; do
        [[ $build != "$directory" && $build != "$directory/"* ]]
    done
    first_entry=$(find "$build" -mindepth 1 -maxdepth 1 -print -quit)
    [[ -z $first_entry ]]
    mkdir -- "$preparing"
    install -m0644 -- "$inputs/$modules/config" "$build/.config"
    flags=(ARCH=arm64 LLVM=1 LOCALVERSION="-${release#*-}" KCONFIG_CONFIG="$build/.config")
    make -C "$tree" O="$build" "${flags[@]}" olddefconfig
    cmp -- "$inputs/$modules/config" "$build/.config"
    make -C "$tree" O="$build" "${flags[@]}" include/config/kernel.release usr_gen_init_cpio
    [[ $(<"$build/include/config/kernel.release") == "$release" ]]
    [[ -f $build/usr/gen_init_cpio && -x $build/usr/gen_init_cpio && ! -L $build/usr/gen_init_cpio ]]
    rmdir -- "$preparing"
fi
[[ ! -e $preparing && ! -L $preparing ]]
[[ $(<"$build/include/config/kernel.release") == "$release" ]]
cmp -- "$inputs/$modules/config" "$build/.config"
[[ -f $build/usr/gen_init_cpio && -x $build/usr/gen_init_cpio && ! -L $build/usr/gen_init_cpio ]]

work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
mkdir -- "$work/result"
archive=$work/fedora-rescue.cpio.gz
image=$work/result/Image
bash "$here/../initramfs/dracut/unified/build-fedora-rescue-cpio.sh" "${entry_profile[@]}" \
    "$entry" "$6" "$runtime" "$8" "$9" "$tree" "$inputs/$modules" "$inputs/$updates/modules.sha256" \
    "$certificate" "$release" "$source" "$build/usr/gen_init_cpio" "$archive" "$SOURCE_DATE_EPOCH" "${archive_profile[@]}"
archive_hash=$(sha256sum < "$archive")
"$here/link-fedora-rescue-image.sh" "$tree" "$build" "$archive" "${archive_hash%% *}" "${11}" "$image" \
    --signed-module-certificate "$certificate" "$certificate_hash" --system-map "$work/result/System.map" "${archive_profile[@]}"
bash "$tree/scripts/extract-ikconfig" "$image" > "$work/result/config"
[[ $(bash "$here/hash-applied-linux-tree.sh" "$tree") == "${12}" ]]
cmp -- "$inputs/$modules/config" "$build/.config"
printf '%s  %s\n' "$4" "$receipt" | sha256sum -c --strict --quiet
image_hash=$(sha256sum < "$image")
boot=null
artifacts=(Image System.map config rescue-image.json)
if [[ $layout == fedora-standalone-usb-rescue-v1 ]]; then
    boot_name=fedora-usb-rescue.boot.img
    boot_image=$work/result/$boot_name
    codec=$inputs/$updates/boot-image
    [[ -f $codec && -x $codec && ! -L $codec ]]
    "$codec" create-bootloader-compat "$image" "$boot_image"
    "$codec" inspect "$boot_image" | jq -e '
        .header_version == 4 and .page_size == 4096 and .image_bytes == 100663296 and
        .ramdisk_bytes == 0 and .signature_bytes == 0 and .os_version_encoded == 570425768 and
        (.avb_footer_present | not)
    ' >/dev/null
    bash "$here/../../tools/build/inspect-embedded-initramfs.sh" \
        "$boot_image" "$work/result/System.map" "$work/readback"
    cmp -- "$archive" "$work/readback/initramfs.cpio.gz"
    boot=$(jq -cer --arg image_sha256 "${image_hash%% *}" --arg archive_sha256 "${archive_hash%% *}" '
        select(.kernel_sha256 == $image_sha256 and .initramfs_sha256 == $archive_sha256)
    ' "$work/readback/receipt.json")
    artifacts+=("$boot_name")
fi
jq -n --slurpfile kernel "$receipt" --arg layout "$layout" --arg inputs_sha256 "$4" --arg entry_sha256 "$6" \
    --arg runtime_sha256 "$9" --arg initramfs_sha256 "${archive_hash%% *}" --arg image_sha256 "${image_hash%% *}" \
    --arg applied_source_sha256 "${12}" --argjson boot "$boot" \
    --argjson source_date_epoch "$SOURCE_DATE_EPOCH" --argjson initramfs_bytes "$(stat -c '%s' -- "$archive")" \
    --argjson image_bytes "$(stat -c '%s' -- "$image")" '
    {schema_version:1, $layout, kernel:$kernel[0], $inputs_sha256, $applied_source_sha256,
     $entry_sha256, $runtime_sha256, $source_date_epoch, $initramfs_sha256, $initramfs_bytes, $image_sha256, $image_bytes}
    | if $boot == null then . else . + {$boot} end
' > "$work/result/rescue-image.json"
(
    cd -- "$work/result"
    sha256sum -- "${artifacts[@]}" > SHA256SUMS
)
mv -T --no-clobber -- "$work/result" "$output"
[[ ! -e $work/result ]]
