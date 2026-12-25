#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise every combination of the privately retained OEM inputs.
set -euo pipefail
export LC_ALL=C
umask 077
here=$(dirname "$(realpath -e "$0")")
mapfile -t rows <"$here/pc-abl-pairs.tsv"
(( $# == ${#rows[@]} && $# > 1 )) || exit 2
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
bases=(); overlays=(); labels=()
for dir in "$@";do
    IFS=$'\t' read -r label base overlay <<<"${rows[${#bases[@]}]}"
    [[ $(sha256sum <"$dir/vendor_boot-2.dtb" |cut -d' ' -f1) == "$base" ]]
    [[ $(sha256sum <"$dir/dtbo-0.dtb" |cut -d' ' -f1) == "$overlay" ]]
    bases+=("$dir/vendor_boot-2.dtb")
    overlays+=("$dir/dtbo-0.dtb")
    labels+=("$label")
done
allowed=0; rejected=0
for i in "${!bases[@]}";do
    for j in "${!overlays[@]}";do
        # Different releases can share an identical board overlay.
        if cmp -s "${overlays[i]}" "${overlays[j]}";then
            result=$(bash "$here/pc-abl-pair.sh" "${bases[i]}" "${overlays[j]}")
            [[ ,$result, == *,"${labels[i]}",* ]]
            ((++allowed))
        else
            if bash "$here/pc-abl-pair.sh" "${bases[i]}" "${overlays[j]}" >"$tmp/out" 2>"$tmp/err";then exit 1;fi
            grep -Fxq 'Unrecognized Uke base and overlay pair' "$tmp/err"
            [[ ! -s $tmp/out ]]
            ((++rejected))
        fi
    done
done
for file in "${bases[0]}" "${overlays[0]}";do
    head -c -1 "$file" >"$tmp/truncated"
    if [[ $file == "${bases[0]}" ]];then
        pair=("$tmp/truncated" "${overlays[0]}")
    else
        pair=("${bases[0]}" "$tmp/truncated")
    fi
    if bash "$here/pc-abl-pair.sh" "${pair[@]}" >"$tmp/out" 2>"$tmp/err";then exit 1;fi
    grep -Fxq 'Unrecognized Uke base and overlay pair' "$tmp/err"
done
echo "ABL input checks passed for $allowed equivalent pairs, $rejected mismatched pairs and two truncations"
