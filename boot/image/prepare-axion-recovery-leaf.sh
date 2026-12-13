#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose an unsigned recovery leaf for a separately authenticated direct AVB descriptor.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# == 6 ]] || {
    printf 'Usage: %s MKBOOTIMG AVBTOOL IMAGE RESCUE_IMAGE_RECEIPT RECEIPT_SHA256 NEW_OUTPUT\n' "${0##*/}" >&2
    exit 2
}
[[ -f $3 && ! -L $3 && -f $4 && ! -L $4 && $5 =~ ^[a-f0-9]{64}$ && ! -e $6 && ! -L $6 ]]
mkbootimg=$(realpath -e -- "$1")
avbtool=$(realpath -e -- "$2")
image=$(realpath -e -- "$3")
image_receipt=$(realpath -e -- "$4")
image_receipt_sha256=$5
output=$(realpath -m -- "$6")
[[ -x $mkbootimg && -x $avbtool && -d ${output%/*} ]]

capacity=104857600
page=4096
kernel_bytes=$(stat -c '%s' -- "$image")
printf '%s  %s\n' "$image_receipt_sha256" "$image_receipt" | sha256sum -c --strict --quiet
read -r image_sha256 release source < <(jq -er --argjson bytes "$kernel_bytes" '
    select(.schema_version==1 and .layout=="axion-uke-rescue-v1" and .image_bytes==$bytes and
        .kernel.schema_version==1 and .kernel.architecture=="aarch64" and
        (.image_sha256|test("^[0-9a-f]{64}$")) and
        (.kernel.kernel_release|test("^[1-9][0-9]*[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) and
        (.kernel.kernel_source_commit|test("^[0-9a-f]{40}$"))) |
    [.image_sha256,.kernel.kernel_release,.kernel.kernel_source_commit] | @tsv
' "$image_receipt")
maximum=$("$avbtool" add_hash_footer --partition_size "$capacity" --calc_max_image_size)
[[ $maximum =~ ^[1-9][0-9]{0,8}$ ]]
((maximum < capacity && maximum % page == 0 && kernel_bytes >= 64 && kernel_bytes <= maximum - page))
payload_bytes=$((page + (kernel_bytes + page - 1) / page * page))
((payload_bytes <= maximum))
printf '%s  %s\n' "$image_sha256" "$image" | sha256sum -c --strict --quiet
read -r text_size linux_flags < <(od -An --endian=little -j16 -N16 -tu8 -- "$image")
[[ $(od -An --endian=little -j56 -N4 -tx4 -- "$image" | tr -d '[:space:]') == 644d5241 ]]
((text_size >= kernel_bytes && text_size <= capacity && (linux_flags & 1) == 0))

work=$(mktemp -d "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
result=$work/result
mkdir -- "$result"
leaf=$result/recovery.img
"$mkbootimg" --header_version 4 --kernel "$image" --output "$leaf"
[[ $(stat -c '%s' -- "$leaf") == "$payload_bytes" && $(head -c8 -- "$leaf") == ANDROID! ]]
read -r written_kernel ramdisk _ header_size < <(od -An --endian=little -j8 -N16 -tu4 -- "$leaf")
[[ $written_kernel == "$kernel_bytes" && $ramdisk == 0 && $header_size == 1584 ]]
[[ $(od -An --endian=little -j40 -N4 -tu4 -- "$leaf" | tr -d '[:space:]') == 4 ]]
[[ $(od -An --endian=little -j1580 -N4 -tu4 -- "$leaf" | tr -d '[:space:]') == 0 ]]
cmp -n "$kernel_bytes" -i "0:$page" -- "$image" "$leaf"

# The original Axion format carries an unsigned footer. The selected slot's
# top-level signed vbmeta must authenticate the exact resulting hash descriptor.
"$avbtool" add_hash_footer --image "$leaf" --partition_name recovery --partition_size "$capacity" \
    --algorithm NONE --hash_algorithm sha256 --salt "$image_sha256"
[[ $(stat -c '%s' -- "$leaf") == "$capacity" ]]
"$avbtool" verify_image --image "$leaf" > "$result/verification.log"
"$avbtool" info_image --image "$leaf" > "$result/avb.info"
for line in "Original image size: +$payload_bytes bytes" "VBMeta offset: +$payload_bytes" \
    'Algorithm: +NONE' 'Partition Name: +recovery' 'Hash Algorithm: +sha256' 'Flags: +0'; do
    grep -Exq "[[:space:]]*$line" "$result/avb.info"
done
cmp -n "$kernel_bytes" -i "0:$page" -- "$image" "$leaf"
printf '%s  %s\n' "$image_sha256" "$image" | sha256sum -c --strict --quiet
printf '%s  %s\n' "$image_receipt_sha256" "$image_receipt" | sha256sum -c --strict --quiet
leaf_sha256=$(sha256sum < "$leaf")
jq -n --arg image_sha256 "$image_sha256" --arg recovery_sha256 "${leaf_sha256%% *}" \
    --arg image_receipt_sha256 "$image_receipt_sha256" --arg release "$release" --arg source "$source" \
    --argjson recovery_bytes "$capacity" --argjson payload_bytes "$payload_bytes" \
    '{schema_version:1, role:"recovery", avb_mode:"direct-hash-leaf", slot_avb_verified:false,
      $image_receipt_sha256, $image_sha256, $recovery_sha256, $recovery_bytes, $payload_bytes,
      kernel_release:$release, kernel_source_commit:$source}' > "$result/receipt.json"
(
    cd -- "$result"
    sha256sum -- recovery.img receipt.json > SHA256SUMS
)
mv -T --no-clobber -- "$result" "$output"
test ! -e "$result"
