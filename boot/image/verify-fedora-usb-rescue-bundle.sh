#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Join a built USB rescue boot container to its exact enrolled raw carrier.
set -Eeuo pipefail
export LC_ALL=C
umask 077

if [[ $# != 6 || ! ${2:-} =~ ^[a-f0-9]{64}$ || ! ${5:-} =~ ^[a-f0-9]{64}$ ||
      ! ${6:-} =~ ^[a-f0-9]{32}$ ]]; then
    echo "Usage: ${0##*/} RESCUE_OUTPUT RECEIPT_SHA256 RAW_USB_CARRIER ENROLLMENT_VERIFIER SIGNER_SPKI_SHA256 COHORT_ID" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
output=$(realpath -e -- "$1")
carrier=$(realpath -e -- "$3")
verifier=$(realpath -e -- "$4")
receipt=$output/rescue-image.json
boot=$output/fedora-usb-rescue.boot.img
for file in "$receipt" "$boot" "$3" "$4"; do
    [[ -f $file && ! -L $file ]]
done
[[ -x $verifier && $(stat -c %s -- "$receipt") -le 16384 &&
    $(stat -c %s -- "$boot") == 100663296 ]]
bytes=$(stat -c %s -- "$carrier")
((bytes > 0 && bytes <= 2199023255552 && bytes % 4096 == 0))
carrier_state=$(stat -c '%d:%i:%s:%y:%z' -- "$carrier")
boot_state=$(stat -c '%d:%i:%s:%y:%z' -- "$boot")

work=$(mktemp -d -- "${TMPDIR:-/tmp}/uke-fedora-usb-rescue.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
head -c 16385 -- "$receipt" > "$work/receipt.json"
printf '%s  %s\n' "$2" "$work/receipt.json" | sha256sum -c --strict --status || {
    echo "The rescue producer receipt does not match the trusted digest." >&2
    exit 1
}
read -r release source < <(jq -er '
    select(.schema_version == 1 and .layout == "fedora-standalone-usb-rescue-v1") |
    select(.boot.boot_bytes == 100663296 and .boot.external_ramdisk_bytes == 0 and .boot.signature_bytes == 0 and
        .boot.kernel_sha256 == .image_sha256 and .boot.kernel_bytes == .image_bytes and
        .boot.initramfs_sha256 == .initramfs_sha256 and .boot.initramfs_bytes == .initramfs_bytes) |
    .kernel | select(.architecture == "aarch64") |
    select(.kernel_release | test("^[1-9][0-9]*[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) |
    select(.kernel_source_commit | test("^[a-f0-9]{40}$")) |
    [.kernel_release, .kernel_source_commit] | @tsv
' "$work/receipt.json")
bash "$here/../../tools/build/inspect-embedded-initramfs.sh" "$boot" --receipt "$work/receipt.json" "$work/readback"

prefix=usr/lib/uke-fedora-rescue
for file in key.pub manifest.bytes manifest.sig policy; do
    relative=$prefix/$file
    awk -v name="$relative" '
        $9 == name { ++total; if ($1 == "-r--r--r--" && $5 > 0 && $5 <= 65536) ++usable }
        END { exit !(total == 1 && usable == 1) }
    ' "$work/readback/initramfs-inventory.txt"
    gzip -dc -- "$work/readback/initramfs.cpio.gz" |
        cpio -i --quiet --to-stdout -- "$relative" > "$work/$file"
    [[ -s $work/$file && $(stat -c %s -- "$work/$file") -le 65536 ]]
done
printf 'schema_version=1\ncohort_id=%s\nkernel_release=%s\nkernel_source_commit=%s\nsigner_spki_sha256=%s\n' \
    "$6" "$release" "$source" "$5" | cmp -s - "$work/policy" || {
    echo "The embedded rescue policy does not match the requested enrollment." >&2
    exit 1
}
"$verifier" --fedora-usb-rescue "$work/key.pub" "$5" "$work/manifest.bytes" "$work/manifest.sig" \
    "$6" "$release" "$source" "$bytes" > "$work/enrollment.json"
expected=$(jq -er --argjson bytes "$bytes" '
    select(.signature_verified == true and .container_bytes == $bytes) |
    .container_sha256 | select(test("^[a-f0-9]{64}$"))
' "$work/enrollment.json")
printf '%s  %s\n' "$expected" "$carrier" | sha256sum -c --strict --status || {
    echo "The USB carrier does not match the enrollment embedded in the rescue boot image." >&2
    exit 1
}
[[ $(stat -c '%d:%i:%s:%y:%z' -- "$carrier") == "$carrier_state" &&
   $(stat -c '%d:%i:%s:%y:%z' -- "$boot") == "$boot_state" ]]
jq -n --arg receipt_sha256 "$2" --arg carrier_sha256 "$expected" --argjson carrier_bytes "$bytes" \
    --slurpfile receipt "$work/receipt.json" \
    '{schema_version:1, $receipt_sha256, boot_sha256:$receipt[0].boot.boot_sha256,
      kernel_release:$receipt[0].kernel.kernel_release, $carrier_sha256, $carrier_bytes}'
