#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the actual Uke primary property parser with the PC release inputs.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 6 ]] || {
    echo "Usage: $0 BOARD_COMMON_MK VENDOR_IMG V4_DIR V4_PIN DTBO GEOMETRY" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
pg=$here/../../boot/android17/penguin
source "$pg/boot-version.sh"
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
penguin_check_board_patch "$1"
avbtool info_image --image "$2" >"$work/vendor"
penguin_check_boot_properties "$work/vendor" vendor
bash "$pg/standalone-leaves.sh" "${@:3}" "$work/leaves"
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/android17-penguin-version.cpp" -lcrypto -o "$work/check"
cd "$work"
avbtool info_image --image leaves/boot-descriptors.img >boot
penguin_check_boot_properties boot boot
./check leaves/boot-descriptors.img
# The old descriptor included the OS property only. A zero v4 header
# cannot act as a fallback if a property is missing.
for value in missing 2026-02-29 2026-12-05; do
    args=(--prop com.android.build.boot.os_version:17)
    if [[ $value != missing ]]; then
        args+=(--prop "com.android.build.boot.security_patch:$value")
    fi
    avbtool make_vbmeta_image "${args[@]}" --output altered.img
    avbtool info_image --image altered.img >info
    if penguin_check_boot_properties info boot 2>error; then exit 1; fi
    if [[ $value != 2026-12-05 ]] && ./check altered.img 2>error; then exit 1; fi
done
cat boot boot >duplicate
if penguin_check_boot_properties duplicate boot 2>error;then exit 1;fi
sed 's/security_patch -> .*/security_patch -> invalid/' vendor >conflict
if penguin_check_boot_properties conflict vendor 2>error;then exit 1;fi
echo "PASS Uke primary boot policy, board and vendor agreement and invalid property controls"
