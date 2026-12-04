#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect an uncompressed arm64 Image in an Android boot v4 container.
set -Eeuo pipefail
export LC_ALL=C

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

receipt=
map=
case $# in
    3)
        image=$1
        map=$2
        output=$3
        ;;
    4)
        [[ $2 == --receipt ]] || fail "Expected --receipt"
        image=$1
        receipt=$3
        output=$4
        ;;
    *) fail "Usage: ${0##*/} BOOT_IMAGE SYSTEM_MAP NEW_OUTPUT_DIRECTORY or BOOT_IMAGE --receipt MANIFEST NEW_OUTPUT_DIRECTORY" ;;
esac
[[ -f $image && -f ${receipt:-${map:-}} ]] || fail "Boot image and its inspection input must be regular files"

read_le32() {
    local file=$1 offset=$2 bytes
    local b0 b1 b2 b3
    bytes=$(od -An -v -N4 -j "$offset" -tx1 -- "$file") || return
    read -r b0 b1 b2 b3 <<< "$bytes"
    [[ $b0$b1$b2$b3 =~ ^[0-9a-f]{8}$ ]] || return 1
    printf '%u\n' "$((16#$b3$b2$b1$b0))"
}

symbol() {
    awk -v name="$1" '
        $3 == name { if ($1 !~ /^[0-9a-fA-F]{16}$/ || ++matches != 1) exit 1; address = $1 }
        END { if (matches != 1) exit 1; print address }
    ' "$map"
}

image_size=$(stat -c %s -- "$image")
kernel_at=4096
((image_size >= kernel_at + 64)) || fail "Truncated boot image"
[[ $(head -c 8 -- "$image") == 'ANDROID!' ]] || fail "Missing Android boot magic"
kernel_size=$(read_le32 "$image" 8)
external_ramdisk_size=$(read_le32 "$image" 12)
header_size=$(read_le32 "$image" 20)
header_version=$(read_le32 "$image" 40)
((header_version == 4 && header_size == 1584)) || fail "Expected an Android boot v4 header"
signature_size=$(read_le32 "$image" 1580)
kernel_end=$((kernel_at + kernel_size))
minimum_size=$((kernel_at + (kernel_size + 4095) / 4096 * 4096 +
    (external_ramdisk_size + 4095) / 4096 * 4096 + signature_size))
((kernel_size >= 64 && minimum_size <= image_size)) || fail "Boot sections exceed the file"
[[ $(read_le32 "$image" "$((kernel_at + 56))") == "$((0x644d5241))" ]] ||
    fail "Expected an uncompressed arm64 Image"

mkdir -m 700 -- "$output"
trap 'find "$output" -maxdepth 1 -type f -delete; rmdir -- "$output"' EXIT
if [[ -n ${receipt:-} ]]; then
    expected=$(jq -er '.boot.initramfs_sha256 | select(test("^[a-f0-9]{64}$"))' "$receipt")
    initramfs_size=$(jq -er '.boot.initramfs_bytes | select(. > 0 and . <= 67108864 and . == floor)' "$receipt")
    # The unified build uses Linux gzip -n -9. The complete hash identifies
    # the initramfs among the embedded streams with the same header.
    printf '\037\213\010\000\000\000\000\000\002\003' > "$output/.gzip-header"
    mapfile -t matches < <(grep -Faob -f "$output/.gzip-header" "$image" | cut -d: -f1 | head -n65)
    ((${#matches[@]} > 0 && ${#matches[@]} <= 64)) || fail "Unexpected candidate count for embedded gzip"
    data_offset=
    for offset in "${matches[@]}"; do
        [[ $offset =~ ^[0-9]{1,10}$ ]] || fail "Invalid gzip candidate offset"
        ((offset >= kernel_at + 64 && offset + initramfs_size <= kernel_end)) || continue
        digest=$(dd if="$image" iflag=skip_bytes,count_bytes skip="$offset" count="$initramfs_size" \
            status=none | sha256sum)
        if [[ ${digest%% *} == "$expected" ]]; then
            [[ -z $data_offset ]] || fail "Embedded archive matched more than once"
            data_offset=$((offset - kernel_at))
        fi
    done
    [[ -n $data_offset ]] || fail "No embedded archive matches the receipt"
    rm -f -- "$output/.gzip-header"
else
    text_address=$(symbol _text)
    initramfs_address=$(symbol __initramfs_start)
    size_address=$(symbol __initramfs_size)
    data_offset=$((16#$initramfs_address - 16#$text_address))
    size_offset=$((16#$size_address - 16#$text_address))
    ((data_offset >= 64 && data_offset < size_offset && size_offset <= kernel_size - 8)) ||
        fail "Initramfs symbols fall outside the expected Image layout"
    initramfs_size=$(read_le32 "$image" "$((kernel_at + size_offset))")
    initramfs_size_high=$(read_le32 "$image" "$((kernel_at + size_offset + 4))")
    ((initramfs_size > 0 && initramfs_size_high == 0 &&
        initramfs_size <= size_offset - data_offset && data_offset + initramfs_size <= kernel_size)) ||
        fail "Embedded initramfs length exceeds the Image"
fi
dd if="$image" of="$output/initramfs.cpio.gz" iflag=skip_bytes,count_bytes \
    skip="$((kernel_at + data_offset))" count="$initramfs_size" status=none
[[ $(stat -c %s -- "$output/initramfs.cpio.gz") == "$initramfs_size" ]] ||
    fail "Short read from embedded initramfs"
gzip -dc -- "$output/initramfs.cpio.gz" |
    cpio -itv --numeric-uid-gid --quiet > "$output/initramfs-inventory.txt"

boot_hash=$(sha256sum < "$image")
kernel_hash=$(dd if="$image" iflag=skip_bytes,count_bytes skip="$kernel_at" count="$kernel_size" \
    status=none | sha256sum)
initramfs_hash=$(sha256sum < "$output/initramfs.cpio.gz")
jq -n \
    --arg boot_sha256 "${boot_hash%% *}" --arg kernel_sha256 "${kernel_hash%% *}" \
    --arg initramfs_sha256 "${initramfs_hash%% *}" \
    --argjson boot_bytes "$image_size" --argjson kernel_bytes "$kernel_size" \
    --argjson external_ramdisk_bytes "$external_ramdisk_size" --argjson signature_bytes "$signature_size" \
    --argjson initramfs_bytes "$initramfs_size" --argjson entries "$(wc -l < "$output/initramfs-inventory.txt")" \
    '{schema_version:1, boot_sha256:$boot_sha256, boot_bytes:$boot_bytes,
      kernel_sha256:$kernel_sha256, kernel_bytes:$kernel_bytes,
      external_ramdisk_bytes:$external_ramdisk_bytes, signature_bytes:$signature_bytes,
      initramfs_sha256:$initramfs_sha256, initramfs_bytes:$initramfs_bytes, entries:$entries}' \
    > "$output/receipt.json"
if [[ -n ${receipt:-} ]]; then
    jq -cS '.boot' "$receipt" | cmp - <(jq -cS . "$output/receipt.json")
fi
trap - EXIT
