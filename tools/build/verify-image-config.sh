#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare a raw arm64 Image's IKCONFIG bytes to the installed kernel config.
set -Eeuo pipefail
export LC_ALL=C
pin=
if [[ $# == 3 && $1 == --read-pinned && $3 =~ ^[a-f0-9]{64}$ ]];then
    pin=$3
    tmp=$(mktemp -d)
    trap 'find "$tmp" -depth -delete' EXIT
    set -- "$2" "$tmp/config"
    : >"$2"
fi
[[ $# == 2 && -f $1 && ! -L $1 && ( -s $2 || -n $pin ) && -f $2 && ! -L $2 ]]
[[ $(od -An -tx1 -j56 -N4 -- "$1" | tr -d ' \n') == 41524d64 ]]
(( $(stat -c %s -- "$2") <= 2097152 ))
markers=$(grep -aobF -e IKCFG_ST -e IKCFG_ED -- "$1")
mapfile -t lines <<< "$markers"
[[ ${#lines[@]} == 2 && ${lines[0]} =~ ^[0-9]+:IKCFG_ST$ && ${lines[1]} =~ ^[0-9]+:IKCFG_ED$ ]]
offset=$((${lines[0]%%:*} + 8))
length=$((${lines[1]%%:*} - offset))
(( length > 0 && length <= 2097152 ))
extract_config() {
    dd if="$1" bs=64K iflag=skip_bytes,count_bytes skip="$offset" count="$length" status=none |gzip -dc
}
if [[ -n $pin ]];then
    extract_config "$1" |head -c 2097153 >"$2"
    (( $(stat -c %s -- "$2") <= 2097152 ))
    [[ $(sha256sum <"$2"|cut -d' ' -f1) == "$pin" ]]
else
    extract_config "$1" |cmp - "$2"
fi
for flag in IKCONFIG ARM64 MODULE_SIG_FORCE; do
    grep -Fxq "CONFIG_$flag=y" "$2"
done
if [[ -n $pin ]];then cat "$2";fi
