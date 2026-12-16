#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build a prelink fragment from pinned Uke ROM inputs and an extracted Senemos core.
set -Eeuo pipefail
export LC_ALL=C
umask 077
inspect=false
if [[ ${1:-} == --inspect ]]; then inspect=true; shift; fi
[[ $# == 10 ]] || {
    echo "Usage: ${0##*/} [--inspect] PROFILE PROFILE_SHA256 INPUTS KERNEL_TREE CORE_ROOT RELEASE GEN_INIT_CPIO HOST_INSPECTOR ARM64_ADAPTER NEW_OUTPUT" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$(realpath -e -- "$1")
pin=$2
inputs=$(realpath -e -- "$3")
tree=$(realpath -e -- "$4")
core=$(realpath -e -- "$5")
release=$6
generator=$(realpath -e -- "$7")
inspector=$(realpath -e -- "$8")
adapter=$(realpath -e -- "$9")
parent=$(realpath -e -- "$(dirname -- "${10}")")
output=$parent/$(basename -- "${10}")
[[ ! -e $output && ! -L $output && $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ ]]
[[ $pin =~ ^[0-9a-f]{64}$ ]]
modules=$core/usr/lib/modules/$release
inventory=$core/usr/lib/senemos/kernel-updates/$release/modules.sha256
cert=$core/usr/share/senemos/uke/$release/module-signing.x509
checker=$tree/native-profile/tests/kernel-module-signatures-contract.sh
work=$(mktemp -d -- "$parent/.android17.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum < "$1" | cut -d' ' -f1; }
copy_checked() {
    local source=$1 dest=$2 limit=$3 expected=$4
    [[ -f $source && ! -L $source && -s $source && $(stat -c%s "$source") -le $limit ]]
    cp --reflink=auto -- "$source" "$dest"
    [[ $(digest "$dest") == "$expected" ]] || { echo "Unexpected digest for ${source##*/}" >&2; exit 1; }
}
lock=$work/profile.json
copy_checked "$profile" "$lock" 65536 "$pin"
jq -es '
    length == 1 and (.[0] |
        .schema_version == 1 and .android_api == 37 and .device == "uke" and
        (.profile_id | test("^[a-z0-9][a-z0-9.-]{0,62}$")) and
        (.files | keys == ["fstab.qcom","init_boot.img","vbmeta.img","vbmeta_system.img"]) and
        (.avb.root_bits == 2048 or .avb.root_bits == 4096) and
        (.avb.system_bits == 2048 or .avb.system_bits == 4096) and
        (.logical_partitions | has("system") and has("product") and has("vendor")) and
        ([.files[],.first_stage_fstab_sha256,.logical_partitions[],.avb.root_key_sha256,.avb.system_key_sha256] |
            all(type=="string" and test("^[0-9a-f]{64}$"))))
' "$lock" >/dev/null
init_hash=$(jq -er '.files["init_boot.img"]' "$lock")
child_hash=$(jq -er '.files["vbmeta_system.img"]' "$lock")
fstab_hash=$(jq -er '.first_stage_fstab_sha256' "$lock")
copy_checked "$inputs/init_boot.img" "$work/init_boot.img" 8388608 "$init_hash"
copy_checked "$inputs/vbmeta.img" "$work/vbmeta.img" 8192 "$(jq -er '.files["vbmeta.img"]' "$lock")"
copy_checked "$inputs/vbmeta_system.img" "$work/vbmeta_system.img" 8192 "$child_hash"
copy_checked "$inputs/fstab.qcom" "$work/source.fstab" 65536 "$(jq -er '.files["fstab.qcom"]' "$lock")"

source "$here/../../image/axion-avb-signatures.sh"
bits=$(jq -er .avb.system_bits "$lock")
verify_avb_rsa "$work/vbmeta.img" "$(jq -er .avb.root_bits "$lock")" "$work/root.key"
verify_avb_rsa "$work/vbmeta_system.img" "$bits" "$work/system.key"
extract_system_chain_key "$work/vbmeta.img" "$bits" "$work/chained.key" > "$work/rollback-location"
cmp "$work/chained.key" "$work/system.key"
[[ $(digest "$work/root.key") == "$(jq -er .avb.root_key_sha256 "$lock")" ]]
[[ $(digest "$work/system.key") == "$(jq -er .avb.system_key_sha256 "$lock")" ]]
flags() { od --endian=big -An -tu4 -j120 -N4 "$1" | xargs; }
root_flags=$(flags "$work/vbmeta.img")
system_flags=$(flags "$work/vbmeta_system.img")
if [[ $inspect == false ]]; then
    "$inspector" --check-android-avb-policy "$work/vbmeta.img" "$work/vbmeta_system.img"
    [[ $root_flags == 0 && $system_flags == 0 ]]
fi

# Keep the normal vbmeta_system chain, disallow formatting, and suppress
# journal replay and fsck for the already read-only calibration partition.
# The derived fstab has its own independent reviewed digest.
sed -E -e '/^system[[:space:]]+\/system[[:space:]]/s/,avb_keys=[^,[:space:]]+$//' \
    -e 's/,formattable(,|$)/\1/g' \
    -e '\|/mnt/vendor/persist[[:space:]]| {s/noatime,nosuid,nodev,barrier=1/ro,noload,noatime,nosuid,nodev/;s/wait,check$/wait/;}' \
    "$work/source.fstab" > "$work/fstab"
[[ $(digest "$work/fstab") == "$fstab_hash" ]] || { echo 'Unexpected first-stage fstab' >&2; exit 1; }
bash "$here/prepare-first-stage.sh" generic-init-boot "$inspector" "$work/init_boot.img" "$init_hash" "$work/generic"
generic_hash=$(jq -er .payload_sha256 "$work/generic/android-ramdisk.json")
jq -n --arg release_id "$release" --arg module_inventory_sha256 "$(digest "$inventory")" \
    --arg module_certificate_sha256 "$(digest "$cert")" \
    '{schema_version:1,architecture:"aarch64",$release_id,$module_inventory_sha256,$module_certificate_sha256}' > "$work/storage.json"
bash "$here/prepare-first-stage-modules.sh" "$tree" "$checker" "$modules" "$inventory" "$cert" \
    "$work/storage.json" "$here/uke-android17.modules" "$work/modules"
bash "$here/assemble-first-stage.sh" "$generator" "$inspector" "$work/generic/first-stage.cpio.gz" \
    "$generic_hash" "$work/fstab" "$fstab_hash" "$work/modules" "$release" "$work/android"
mkdir "$work/result"
receipt=$work/result/android-ramdisk.json
jq -e --arg pin "$pin" --argjson inspect "$inspect" --argjson root_flags "$root_flags" \
    --argjson system_flags "$system_flags" --slurpfile p "$lock" --slurpfile storage "$work/storage.json" '
    select(.release_id==$storage[0].release_id and .fstab_sha256==$p[0].first_stage_fstab_sha256) |
    . + $storage[0] + ($p[0] | {profile_id,android_api,device,logical_partitions,
        vbmeta_sha256:.files["vbmeta.img"],vbmeta_system_sha256:.files["vbmeta_system.img"],
        source_fstab_sha256:.files["fstab.qcom"],
        init_boot_sha256:.files["init_boot.img"]}) +
    {profile_sha256:$pin,evidence_class:(if $inspect then "inspection" else "prelink" end),
     avb_root_flags:$root_flags,avb_system_flags:$system_flags,storage_admission:"uke-separate-fedora-v1",
     persist_block_readonly:true,metadata_encryption:"wrappedkey_v0"}
' "$work/android/android-ramdisk.json" > "$receipt"
cp "$receipt" "$work/android/android-ramdisk.json"
fragment=$work/fragment
bash "$here/stage-systemd-first-stage.sh" --prelink "$adapter" "$inspector" "$work/android" \
    "$work/vbmeta_system.img" "$child_hash" "$release" "$fragment"
path=$fragment/usr/lib/uke-shared-android
"$inspector" --verify-dualboot-android "$path/manifest" "$path/first-stage.cpio.gz" "$work/vbmeta_system.img"
if [[ $inspect == true ]]; then
    (cd "$work/result"; sha256sum android-ramdisk.json >SHA256SUMS)
    echo "Inspection only. AVB flags root=$root_flags system=$system_flags. No boot fragment exported."
else
    mv -T -- "$fragment" "$work/result/fragment"
    (cd "$work/result"; sha256sum android-ramdisk.json fragment/SHA256SUMS >SHA256SUMS)
fi
mv -nT -- "$work/result" "$output"
[[ ! -e $work/result ]]
