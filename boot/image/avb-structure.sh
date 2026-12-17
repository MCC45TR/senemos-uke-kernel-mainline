#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The ABL handoff covers the AVB structures, excluding partition padding.
# Preserve the original files and reject any nonzero bytes past the end.
uke_avb_structure() {
    local file=$1 auth aux count size
    [[ -f $file && ! -L $file ]] || return 1
    size=$(stat -c%s "$file") || return 1
    [[ $size -ge 256 && $size -le 8192 && $(head -c4 "$file") == AVB0 ]] || return 1
    read -r auth aux < <(od -An --endian=big -t u8 -j12 -N16 "$file") || return 1
    [[ $auth =~ ^[0-9]{1,4}$ && $aux =~ ^[0-9]{1,4}$ ]] || return 1
    count=$((256+auth+aux))
    (( auth && aux && auth%64==0 && aux%64==0 && count<=size )) || return 1
    cmp -s -n "$((size-count))" "$file" /dev/zero "$count" 0 || return 1
    head -c "$count" "$file"
}
