#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check an offline capture of the exact Uke AxionOS OTA admission inputs.
set -Eeuo pipefail
export LC_ALL=C
capture_class=recovery-readback
if [[ ${1:-} == --fixture ]]; then
    capture_class=fixture
    shift
fi
if (( $# != 3 )) || [[ $1 != _a && $1 != _b ]] || [[ ! $3 =~ ^[a-f0-9]{64}$ ]]; then
    printf 'Usage: %s [--fixture] _a|_b CAPTURE_DIRECTORY SHA256SUMS_SHA256\n' "${0##*/}" >&2
    exit 64
fi
reject() { printf 'AxionOS OTA preflight refused. %s\n' "$1" >&2; exit 1; }
expected_slot=$1
capture=$(realpath -e -- "$2")
inventory_sha=$3
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$(jq -er '.profile_id' "$here/../initramfs/android/axion-uke-20261123.json")
cd -- "$capture"
files=(observation.json misc-vab.before misc-vab.after state.before state.after
    boot_a.primary boot_a.backup boot_b.primary boot_b.backup)
for file in SHA256SUMS "${files[@]}"; do
    [[ -f $file && ! -L $file && $(stat -c %s -- "$file") -le 16384 ]] ||
        reject 'The bounded capture inventory is incomplete.'
done
printf '%s  SHA256SUMS\n' "$inventory_sha" | sha256sum --check --strict --status ||
    reject 'The supplied inventory pin does not match.'
awk 'NF == 2 && $1 ~ /^[a-f0-9]+$/ && length($1) == 64 { print $2; next } { exit 1 }' SHA256SUMS |
    sort | cmp -s - <(printf '%s\n' "${files[@]}" | sort) ||
    reject 'The capture inventory must contain exactly the required files.'
sha256sum --check --strict --status SHA256SUMS || reject 'The captured file bytes changed.'

if ! jq -se --arg class "$capture_class" --arg profile "$profile" --arg slot "$expected_slot" '
    length == 1 and (.[0] |
        keys == ["capture_class","gpt","metadata","profile_id","readback","schema_version"] and
        .schema_version == 1 and .capture_class == $class and .profile_id == $profile and
        .readback.before == .readback.after and
        (.readback | keys == ["after","before"]) and
        (.readback.before | keys == ["boot_id_sha256","bootconfig_slot_suffix","property_slot_suffix"] and
            (.boot_id_sha256 | type == "string" and test("^[a-f0-9]{64}$")) and
            .bootconfig_slot_suffix == $slot and .property_slot_suffix == $slot) and
        .gpt == {primary_and_backup_crc_verified:true, exact_device_partition_binding:true,
            unchanged_during_capture:true} and
        (.metadata | keys == ["checkpoint","device_binding","filesystem","mount_root","norecovery",
                "ota_entries","read_only","snapshot_entries","snapshot_mappers","stable_reads"] and
            .device_binding == "gpt-metadata" and .filesystem == "f2fs" and .mount_root == "/" and
            .read_only == true and .norecovery == true and .stable_reads == true and
            (.ota_entries | sort == ["snapshots","state"]) and
            .snapshot_entries == [] and .snapshot_mappers == [] and .checkpoint == "absent"))
' observation.json >/dev/null; then
    reject 'The selected slot, verified GPT, and complete read-only metadata observations must agree.'
fi

[[ $(stat -c %s misc-vab.before) == 64 && $(stat -c %s misc-vab.after) == 64 ]] &&
    cmp -s misc-vab.before misc-vab.after || reject 'The Virtual A/B record is incomplete or changed.'
# Packed AOSP v2 header, little-endian magic, NONE, two known source slots,
# and 57 reserved zero bytes. Do not infer state from an uninitialized block.
vab_hex=$(xxd -p -c64 misc-vab.before)
[[ $vab_hex == 02b00a7456000[01]"$(printf '%0114d' 0)" ]] ||
    reject 'The existing Virtual A/B message does not report exact NONE.'
[[ ! -s state.before && ! -s state.after ]] ||
    reject 'The on-disk SnapshotUpdateStatus is not its canonical empty NONE encoding.'

read_slot_flags() {
    local name=$1 file=$1.primary suffix=${1#boot_} first last flags
    [[ $(stat -c %s -- "$file") == 128 && $(stat -c %s -- "$name.backup") == 128 ]] &&
        cmp -s -- "$file" "$name.backup" || reject 'Primary and backup boot entries differ.'
    [[ $(xxd -p -c72 -s56 -l72 "$file") == "62006f006f0074005f00$(printf '%s' "$suffix" | xxd -p)00$(printf '%0120d' 0)" &&
        $(xxd -p -c16 -l16 "$file") != 00000000000000000000000000000000 &&
        $(xxd -p -c16 -s16 -l16 "$file") != 00000000000000000000000000000000 ]] ||
        reject 'The slot entry does not identify the expected boot partition.'
    read -r first last < <(od -An -tu8 --endian=little -j32 -N16 -- "$file")
    [[ $first =~ ^[1-9][0-9]{0,17}$ && $last =~ ^[1-9][0-9]{0,17}$ && $first -le $last ]] ||
        reject 'The boot entry extent is invalid.'
    read -r flags < <(od -An -tu1 -j54 -N1 -- "$file")
    printf '%s\n' "$flags"
}
flags_a=$(read_slot_flags boot_a)
flags_b=$(read_slot_flags boot_b)
case "$expected_slot" in
    _a) selected=$flags_a other=$flags_b ;;
    _b) selected=$flags_b other=$flags_a ;;
esac
# Qualcomm stores active at bit 50 and unbootable at bit 55 of GPT attributes.
(( (selected & 0x84) == 0x04 && (other & 0x04) == 0 )) ||
    reject 'The selected boot slot is not uniquely active and bootable in GPT.'

printf 'AxionOS OTA preflight %s observations validated for %s.\n' "$capture_class" "$expected_slot"
