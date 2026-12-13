#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compose Android first-stage from the Senemos build's signed modules.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 8 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO LINUX_TREE MODULE_ROOT DER_CERT RELEASE AXION_INPUT_DIR VBMETA_SYSTEM_SHA256 NEW_OUTPUT" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
generator=$(realpath -e -- "$1")
tree=$(realpath -e -- "$2")
modules=$(realpath -e -- "$3")
certificate=$(realpath -e -- "$4")
release=$5
inputs=$(realpath -e -- "$6")
vbmeta_pin=$7
output=$(realpath -m -- "$8")
[[ $(uname -m) == aarch64 && ${modules##*/} == "$release" ]]
[[ $release =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ ]]
[[ $vbmeta_pin =~ ^[a-f0-9]{64}$ && ! -e $output && ! -L $output ]]
child=$inputs/vbmeta_system.img
[[ -f $child && ! -L $child && $(stat -c %s -- "$child") -le 8192 ]]
[[ $(sha256sum < "$child" | cut -d ' ' -f 1) == "$vbmeta_pin" ]]

work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
install -m400 -- "$child" "$work/vbmeta_system.img"
g++ -std=c++20 -O2 -Wall -Wextra -Werror -static -s -ffunction-sections -fdata-sections \
    -Wl,--gc-sections "$here/../uke-boot-dispatch.cpp" "$here/../unified-payload.cpp" \
    -lsodium -lz -o "$work/adapter"
(
    cd -- "$modules"
    find kernel -type f -print0 | sort -z | xargs -0 -r sha256sum
) > "$work/modules.sha256"
bash "$here/build-axion-first-stage.sh" "$generator" "$work/adapter" "$tree" "$modules" \
    "$work/modules.sha256" "$certificate" "$release" "$inputs" "$work/android"
mkdir "$work/result"
bash "$here/stage-systemd-first-stage.sh" --prelink "$work/adapter" "$work/adapter" \
    "$work/android" "$work/vbmeta_system.img" "$vbmeta_pin" "$release" "$work/result/fragment"
jq --arg cert "$(sha256sum < "$certificate" | cut -d ' ' -f 1)" \
    --arg modules "$(sha256sum < "$work/modules.sha256" | cut -d ' ' -f 1)" --arg vbmeta "$vbmeta_pin" '
    . + {module_certificate_sha256:$cert,module_inventory_sha256:$modules,
         vbmeta_system_sha256:$vbmeta,evidence_class:"prelink"}
' "$work/android/android-ramdisk.json" > "$work/result/android-ramdisk.json"
mv -T --no-clobber -- "$work/result" "$output"
[[ ! -e $work/result ]]
