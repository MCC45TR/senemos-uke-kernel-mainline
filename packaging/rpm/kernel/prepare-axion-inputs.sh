#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build Source644 from a matched GMS cohort. Keep the verification receipt
# outside the RPM and use its archive hash in the cumulative kernel recipe.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
umask 077
[[ $# == 6 ]] || {
    echo "Usage: ${0##*/} STOCK_DIR SIGNED_CHILD CHILD_SHA256 AVBPUBKEY_SHA256 SYSTEM_VERITY_ROOT NEW_DIR" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
layer=$repo/kernel/patches/boot/uke-axion-memory-738
stock=$(realpath -e -- "$1")
[[ -d $stock && -f $2 && ! -L $2 && ! -e $6 && ! -L $6 ]]
output=$(realpath -m -- "$6")
[[ ! -e $output && ! -L $output ]]
tmp=$(mktemp -d -- "$output.work.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
mkdir "$tmp/inputs" "$tmp/result"
members=(fstab.qcom init_boot.img vbmeta_system.img)
copy() {
    [[ -f $1 && ! -L $1 && $(stat -c %s -- "$1") -le $3 ]]
    head -c "$(($3 + 1))" -- "$1" > "$tmp/inputs/$2"
    chmod 0644 "$tmp/inputs/$2"
}
for name in "${members[@]}"; do copy "$stock/$name" "$name" 8388608; done
members+=(vbmeta_system.signed.img)
copy "$2" vbmeta_system.signed.img 4096
reference=$(jq -er '.files["vbmeta_system.img"]' "$layer/axion-uke-20261208-gms.json")
lock=$(bash "$layer/select-profile.sh" "$tmp/inputs" "$reference")
[[ $lock == "$layer/axion-uke-20261208-gms.json" ]]
bash "$repo/boot/image/verify-axion-system-child.sh" "$tmp/inputs/vbmeta_system.img" \
    "$tmp/inputs/vbmeta_system.signed.img" "$3" "$4" "$5" > "$tmp/verified"
archive=uke-shared-axion-20261208-gms-inputs.tar.xz
tar --sort=name --format=gnu --mtime=@1797033600 --numeric-owner --owner=0 --group=0 \
    -C "$tmp/inputs" -cJf "$tmp/result/$archive" "${members[@]}"
hash=$(sha256sum < "$tmp/result/$archive" | cut -d ' ' -f1)
jq --arg archive "$archive" --arg sha "$hash" --slurpfile lock "$lock" '
    . + {source644:$archive,source644_sha256:$sha,fastboot_sha256:$lock[0].fastboot_sha256,
         fstab_sha256:$lock[0].files["fstab.qcom"],init_boot_sha256:$lock[0].files["init_boot.img"]}
' "$tmp/verified" > "$tmp/result/inputs.json"
mv -T --no-clobber -- "$tmp/result" "$output"
[[ ! -e $tmp/result ]]
