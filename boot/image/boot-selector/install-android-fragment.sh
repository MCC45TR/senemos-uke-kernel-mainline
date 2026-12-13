#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Consume a pinned Android handoff fragment inside the signed boot build.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 || $# == 6 ]]
fragment=$1 pin=$2 release=$3 init=$4
[[ -d $fragment && ! -L $fragment && -d $init && ! -L $init ]]
fragment=$(realpath -- "$fragment")
here=$(cd -- "$(dirname -- "$0")" && pwd)
[[ $pin =~ ^[a-f0-9]{64}$ ]]
[[ $release =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ ]]
paths=(etc/uke-shared-boot.profile usr/libexec/uke-android-first-stage
       usr/lib/uke-shared-android/manifest usr/lib/uke-shared-android/first-stage.cpio.gz)
[[ -f $fragment/SHA256SUMS && ! -L $fragment/SHA256SUMS ]]
[[ $(stat -c %s -- "$fragment/SHA256SUMS") -le 1024 ]]
[[ $(sha256sum < "$fragment/SHA256SUMS" | cut -d ' ' -f 1) == "$pin" ]]
cmp <(printf '%s\n' "${paths[@]}" | sort) <(cut -c 67- "$fragment/SHA256SUMS" | sort)
for path in "${paths[@]}"; do
    [[ -f $fragment/$path && $(realpath -- "$fragment/$path") == "$(realpath -- "$fragment")/$path" ]]
    [[ ! -e $init/$path && ! -L $init/$path ]]
done
(cd -- "$fragment"; sha256sum --check --strict --quiet SHA256SUMS)
printf 'uke-shared-boot-v1\n%s\n' "$release" | cmp - "$fragment/etc/uke-shared-boot.profile"
[[ $(sed -n '1p' "$fragment/usr/lib/uke-shared-android/manifest") == 'uke-android-first-stage 1' &&
   $(sed -n '2p' "$fragment/usr/lib/uke-shared-android/manifest") == "$release" ]]
readelf -hW "$fragment/usr/libexec/uke-android-first-stage" | grep -Eq 'Machine:.*AArch64'
headers=$(readelf -lW "$fragment/usr/libexec/uke-android-first-stage")
dynamic=$(readelf -dW "$fragment/usr/libexec/uke-android-first-stage")
[[ $headers != *INTERP* && $dynamic != *NEEDED* ]]
audit=$(mktemp -d -- "${init}.android-audit.XXXXXXXX")
trap 'find "$audit" -depth -delete' EXIT
gzip -dc -- "$fragment/usr/lib/uke-shared-android/first-stage.cpio.gz" |
    (cd -- "$audit"; cpio -id --quiet --no-absolute-filenames --no-preserve-owner --nonmatching 'dev/*')
bash "$here/../../audit/check-target-payload.sh" "$audit"
if [[ $# == 6 ]]; then
    android_modules=$audit/lib/modules/$release
    [[ -d $android_modules/kernel && $(realpath -- "$android_modules/kernel") == "$android_modules/kernel" ]]
    find "$audit" -type f -name '*.ko*' ! -path "$android_modules/kernel/*" -print > "$audit/unexpected-modules"
    [[ ! -s $audit/unexpected-modules ]]
    bash "$here/../../../tests/kernel-module-signatures-contract.sh" "$5" "$android_modules" "$6"
fi
install -Dm644 "$fragment/etc/uke-shared-boot.profile" "$init/etc/uke-shared-boot.profile"
install -Dm755 "$fragment/usr/libexec/uke-android-first-stage" "$init/usr/libexec/uke-android-first-stage"
for file in manifest first-stage.cpio.gz; do
    install -Dm400 "$fragment/usr/lib/uke-shared-android/$file" "$init/usr/lib/uke-shared-android/$file"
done
(cd -- "$init"; sha256sum --check --strict --quiet "$fragment/SHA256SUMS")
