#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Read the embedded Android first stage from a signed Senemos core on the PC.
set -Eeuo pipefail
export LC_ALL=C
umask 077
mode=--penguin
if [[ ${1:-} == --inspect ]];then mode=$1;shift;fi
[[ $# == 5 ]] || {
    echo "Usage: $0 [--inspect] RPMDB CORE_RPM CORE_SHA256 PENGUIN_INPUTS INPUT_PIN" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../.." && pwd)
db=$(realpath -e "$1")
core=$(realpath -e "$2")
inputs=$(realpath -e "$4")
pin=$5
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" |cut -d' ' -f1; }
[[ $(df -B1 --output=avail .|tail -1) -gt 3221225472 && $(stat -c%s "$core") -le 1073741824 ]]
[[ $3 =~ ^[a-f0-9]{64}$ && $pin =~ ^[a-f0-9]{64}$ && $(digest "$inputs/SHA256SUMS") == "$pin" ]]
cp --reflink=auto "$core" core.rpm
[[ $(digest core.rpm) == "$3" ]]
rpmkeys --dbpath "$db" --checksig -v core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
info=$(rpm --dbpath "$db" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}' core.rpm)
[[ $info =~ ^senemos-uke-linux-kernel-mainline-dev-core\ aarch64\ (7\.3\.[0-9]+)\ ([1-9][0-9]*)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-${BASH_REMATCH[2]}-unstable
mod=usr/lib/modules/$release
base=usr/lib/senemos/kernel-updates/$release
cert=usr/share/senemos/uke/$release/module-signing.x509
rpm2cpio core.rpm |cpio -id --quiet --no-absolute-filenames \
    "./$base/linux.img" "./$base/shared-signing-input/*" "./$base/modules.sha256" "./$cert" \
    "./$mod/config" "./$mod/System.map" "./$mod/uke-boot-selector"
bundle=$base/shared-signing-input
linked=$bundle/unified-boot-manifest.json
(cd "$bundle";sha256sum --strict --quiet -c SHA256SUMS)
cmp "$base/linux.img" "$bundle/senemos-uke-unified.boot.img"
cmp "$base/modules.sha256" "$bundle/modules.sha256"
cmp "$mod/config" "$bundle/.config"
bash "$repo/tools/build/inspect-embedded-initramfs.sh" "$base/linux.img" "$mod/System.map" embedded
jq -e --arg release "$release" --slurpfile extracted embedded/receipt.json \
    --arg cert "$(digest "$cert")" --arg inventory "$(digest "$base/modules.sha256")" '
    .release_id==$release and .boot==$extracted[0] and
    .module_certificate_sha256==$cert and .module_inventory_sha256==$inventory' "$linked" >/dev/null
check=$repo/boot/image/check-shared-android-link.sh
args=(embedded/initramfs.cpio.gz "$linked" "$mod/config" "$mod/uke-boot-selector")
bash "$check" --inspect "${args[@]}"
# Two cores can share an ABI and selector executable but differ in the
# initrd script that discovers partitions. Require the reviewed checkout
# for new v4 inputs. Leave historical read-only inspection available.
if [[ $mode == --penguin ]];then
    gzip -dc "${args[0]}" >outer
    cpio --quiet -it <outer >members
    match_route(){
        if [[ $(grep -Fxc "$1" members) != 1 ]] ||
            ! cpio --quiet -i --to-stdout "$1" <outer |
                cmp -s - "$repo/boot/image/boot-selector/$2";then
            echo "Missing, duplicate or outdated shared boot member: $1" >&2
            exit 1
        fi
    }
    match_route usr/libexec/uke-shared-boot shared-boot-initrd.sh
    match_route usr/libexec/uke-shared-boot-routing shared-boot.sh
    match_route usr/lib/systemd/system/uke-shared-boot.service uke-shared-boot.service
fi
profile=$(jq -er .android_bootstrap.profile_id "$linked")
if [[ $profile == penguin-uke-senemos || $mode == --penguin ]];then
    bash "$check" --penguin "$inputs" "$pin" "${args[@]}"
else
    if bash "$check" --penguin "$inputs" "$pin" "${args[@]}" 2>refused;then exit 1;fi
    grep -Fxq "Expected PenguinOS, found $profile" refused
    echo "Inspection only. This image cannot be used as PenguinOS."
fi
# Check the bytes as well as the profile label.
jq '.android_bootstrap.payload_sha256=("0"*64)' "$linked" >changed.json
if bash "$check" --inspect "${args[0]}" changed.json "${args[2]}" "${args[3]}";then exit 1;fi
cp "${args[3]}" changed
chmod u+w changed
printf X >>changed
if bash "$check" --inspect "${args[@]:0:3}" changed >error 2>&1;then exit 1;fi
echo "PASS $release signed kernel readback and altered selector and payload digest controls"
