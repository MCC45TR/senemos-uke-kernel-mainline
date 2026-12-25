#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare every pinned input pair with one independent device snapshot.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# -ge 5 && $4 =~ ^7[.]3[.][89]-[1-9][0-9]*-unstable$ ]] || exit 2
here=$(dirname "$(realpath -e "$0")")
tree=$1; config=$2; live=$3; release=$4
shift 4
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for path in "$config" "$live"; do
    [[ -f $path && $(stat -c %s "$path") -le 2097152 ]]
done
cp -- "$live" "$tmp/live"
cp -- "$config" "$tmp/config"
declare -A checked=()
declare -a inputs=()
for dir in "$@";do
    input="$tmp/pair-${#inputs[@]}"
    mkdir "$input"
    for name in vendor_boot-2.dtb dtbo-0.dtb; do
        [[ -f $dir/$name && $(stat -c %s "$dir/$name") -le 2097152 ]]
        cp -- "$dir/$name" "$input/$name"
    done
    versions=$(bash "$here/pc-abl-pair.sh" "$input/vendor_boot-2.dtb" "$input/dtbo-0.dtb")
    IFS=, read -ra ids <<<"$versions"
    for id in "${ids[@]}";do
        if [[ -v checked[$id] ]];then echo "Duplicate input for $id" >&2;exit 1;fi
        checked[$id]=1
    done
    inputs+=("$input")
    echo "$versions" >"$input/versions"
done
while IFS=$'\t' read -r id _;do
    if [[ ! -v checked[$id] ]];then echo "Missing input for $id" >&2;exit 1;fi
done <"$here/pc-abl-pairs.tsv"
for input in "${inputs[@]}";do
    bash "$here/pc-abl-replay.sh" "$tree" "$tmp/config" "$input/vendor_boot-2.dtb" \
        "$input/dtbo-0.dtb" "$tmp/live" "$release" >"$input/report"
done
for input in "${inputs[@]}";do
    awk -v versions="$(<"$input/versions")" -v first="${inputs[0]}/report" '
        NR==1 {if(FILENAME==first) print "firmware\t" $0; next}
        {print versions "\t" $0}' "$input/report"
done
