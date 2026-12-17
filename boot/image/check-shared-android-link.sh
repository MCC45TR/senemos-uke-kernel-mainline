#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check actual initramfs bytes recovered from the linked Senemos boot image.
set -Eeuo pipefail
export LC_ALL=C
umask 077
repo=$(cd "$(dirname "$0")/../.." && pwd)
case ${1:-} in
    --inspect) strict=false;shift ;;
    --penguin) strict=true;inputs=$(realpath -e "$2");pin=$3;shift 3 ;;
    *) exit 2 ;;
esac
[[ $# == 4 ]] || {
    echo "Usage: $0 {--inspect|--penguin INPUTS INPUT_PIN} EMBEDDED_CPIO_GZ UNIFIED_MANIFEST CONFIG SELECTOR" >&2
    exit 2
}
archive=$(realpath -e "$1")
manifest=$(realpath -e "$2")
config=$(realpath -e "$3")
selector=$(realpath -e "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" |cut -d' ' -f1; }
release=$(jq -er --arg hash "$(digest "$archive")" --arg config "$(digest "$config")" '
    .android_bootstrap as $a |
    select(.schema_version==1 and .architecture=="aarch64" and .boot_profile=="systemd-shared-v1"
        and .boot.initramfs_sha256==$hash and .config_sha256==$config and .boot.external_ramdisk_bytes==0
        and .release_id==$a.release_id and $a.evidence_class=="prelink"
        and .module_certificate_sha256==$a.module_certificate_sha256
        and .module_inventory_sha256==$a.module_inventory_sha256
        and .payloads==[{target_os:"linux",profile_id:"linux"},{target_os:"android",profile_id:$a.profile_id}])
        | .release_id' "$manifest")
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ ]]
grep -Fxq 'CONFIG_INITRAMFS_FORCE=y' "$config"
# Read exact names only. Do not unpack a device node, link or arbitrary path.
gzip -dc "$archive" >outer
cpio --quiet -it <outer >outer.list
read_member() {
    [[ $(grep -Fxc "$2" "$1.list") == 1 ]]
    cpio --quiet -i --to-stdout "$2" <"$1"
}
base=usr/lib/uke-shared-android
read_member outer usr/libexec/uke-boot-selector |cmp - "$selector"
read_member outer etc/uke-shared-boot.profile |cmp - <(printf 'uke-shared-boot-v1\n%s\n' "$release")
read_member outer usr/libexec/uke-android-first-stage >adapter
readelf -hW adapter |grep -E 'Machine:.*AArch64' >/dev/null
read_member outer "$base/manifest" >handoff
read_member outer "$base/first-stage.cpio.gz" >first.gz
gzip -dc first.gz >inner
cpio --quiet -it <inner >inner.list
read_member inner init >init
read_member inner first_stage_ramdisk/fstab.qcom >fstab.qcom
child=$(jq -er '.android_bootstrap.vbmeta_system_sha256' "$manifest")
[[ $child =~ ^[a-f0-9]{64}$ ]]
bytes=$(awk 'NR==4{print $1}' handoff)
[[ $bytes =~ ^[1-9][0-9]{2,3}$ ]] && ((bytes>=256 && bytes<=8192)) || exit 1
printf 'uke-android-first-stage 1\n%s\n%s %s %s\n%s %s\n' "$release" \
    "$(stat -c%s first.gz)" "$(stat -c%s inner)" "$(digest first.gz)" "$bytes" "$child" |cmp - handoff
profile=$(jq -er --arg payload "$(digest first.gz)" --arg fstab "$(digest fstab.qcom)" \
    --argjson size "$(stat -c%s inner)" --argjson compressed "$(stat -c%s first.gz)" '
    .android_bootstrap | select(.payload_sha256==$payload and .fstab_sha256==$fstab and
        .archive_bytes==$size and .compressed_bytes==$compressed) | .profile_id' "$manifest")
if [[ $strict == false ]];then
    echo "Embedded Android profile is $profile for $release"
    exit 0
fi
[[ $profile == penguin-uke-senemos ]] || { echo "Expected PenguinOS, found $profile" >&2;exit 1; }
[[ $pin =~ ^[a-f0-9]{64}$ && $(digest "$inputs/SHA256SUMS") == "$pin" ]]
cp "$inputs/vbmeta_system.img" .
[[ $(digest vbmeta_system.img) == "$child" && $(stat -c%s vbmeta_system.img) == "$bytes" ]]
sha256sum init fstab.qcom vbmeta_system.img |cmp - "$inputs/SHA256SUMS"
jq -e --arg pin "$pin" --arg init "$(digest init)" '.android_bootstrap |
    .input_manifest_sha256==$pin and .init_sha256==$init and .device=="uke" and .android_api==37 and
    .storage_admission=="uke-separate-fedora-v1" and .persist_block_readonly==true and
    .metadata_encryption=="wrappedkey_v0" and .missing_android_config==[]' "$manifest" >/dev/null
while read -r option;do grep -Fxq "$option" "$config";done <"$repo/kernel/configs/features/uke-android17.config"
dir=lib/modules/$release
read_member inner "$dir/modules.options" |cmp - <(printf 'options qcom_ice use_wrapped_keys=1\n')
read_member inner "$dir/modules.load" |cmp - <(sed 's/\.zst$//' "$repo/boot/initramfs/android/uke-android17.modules")
echo "Verified embedded PenguinOS init, fstab, child, selector and module controls for $release"
