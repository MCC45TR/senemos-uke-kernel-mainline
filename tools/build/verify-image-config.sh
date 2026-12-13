#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare a raw arm64 Image's IKCONFIG bytes to the installed kernel config.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -f $1 && ! -L $1 && -s $2 && -f $2 && ! -L $2 ]]
[[ $(od -An -tx1 -j56 -N4 -- "$1" | tr -d ' \n') == 41524d64 ]]
(( $(stat -c %s -- "$2") <= 2097152 ))
markers=$(grep -aobF -e IKCFG_ST -e IKCFG_ED -- "$1")
mapfile -t lines <<< "$markers"
[[ ${#lines[@]} == 2 && ${lines[0]} =~ ^[0-9]+:IKCFG_ST$ && ${lines[1]} =~ ^[0-9]+:IKCFG_ED$ ]]
offset=$((${lines[0]%%:*} + 8))
length=$((${lines[1]%%:*} - offset))
(( length > 0 && length <= 2097152 ))
dd if="$1" bs=64K iflag=skip_bytes,count_bytes skip="$offset" count="$length" status=none |
    gzip -dc | cmp - "$2"
for flag in IKCONFIG ARM64 MODULE_SIG_FORCE; do
    grep -Fxq "CONFIG_$flag=y" "$2"
done
