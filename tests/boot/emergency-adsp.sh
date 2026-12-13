#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
# shellcheck source=../../boot/initramfs/dracut/uke-emergency-adsp.sh
source "$here/../../boot/initramfs/dracut/uke-emergency-adsp.sh"
[[ $(boot_slot 'rootwait androidboot.slot_suffix=_b quiet') == b ]]
[[ $(boot_slot 'rootwait androidboot.slot_suffix=_a quiet') == a ]]
[[ -z $(boot_slot 'rootwait') ]]
reject() {
    if "$@"; then
        printf 'Unexpectedly accepted %s\n' "$*" >&2
        exit 1
    fi
}
reject boot_slot 'androidboot.slot_suffix=_a androidboot.slot_suffix=_b'
reject boot_slot 'androidboot.slot_suffix=_b androidboot.slot_suffix=_b'
reject boot_slot 'androidboot.slot_suffix=_c'
[[ $(bootconfig_slot <<< 'androidboot.slot_suffix = "_b"') == b ]]
[[ -z $(bootconfig_slot <<< 'other = "value"') ]]
reject bootconfig_slot <<< $'androidboot.slot_suffix = "_a"\nandroidboot.slot_suffix = "_b"'

work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir firmware staged
for i in {00..54}; do
    printf X > "firmware/adsp.b$i"
done
truncate -s "$((25829350-55))" firmware/adsp.mdt
for file in firmware/*; do
    hash=$(sha256sum < "$file")
    printf '%s %s %s\n' "${hash%% *}" "$(stat -c %s "$file")" "${file##*/}"
done > manifest
stage_adsp firmware '' manifest
stage_adsp firmware staged manifest
diff -q -r firmware staged
reject stage_adsp firmware staged manifest
sed '$d' manifest > incomplete
reject stage_adsp firmware '' incomplete
sed '1s/adsp.b00/..\/foreign/' manifest > foreign
reject stage_adsp firmware '' foreign
printf Y > firmware/adsp.b00
reject stage_adsp firmware '' manifest
printf XX > firmware/adsp.b00
reject stage_adsp firmware '' manifest
unlink firmware/adsp.b00
ln -s adsp.b01 firmware/adsp.b00
reject stage_adsp firmware '' manifest
unlink firmware/adsp.b00
reject stage_adsp firmware '' manifest
echo 'Emergency ADSP slot selection, complete firmware copy and failure cases passed'
