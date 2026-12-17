#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Measure an existing Uke recovery, without importing its properties.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] || {
    echo "Usage: $0 SLOT recovery_SLOT.img PARTITION_SHA256 NEW_DIRECTORY" >&2
    exit 2
}
[[ $1 =~ ^[ab]$ && $3 =~ ^[0-9a-f]{64}$ && ! -e $4 && ! -L $4 &&
   ${2##*/} == "recovery_$1.img" && -f $2 && ! -L $2 && -O $2 && $(stat -c%a "$2") == 600 &&
   $(stat -c%s "$2") == 104857600 ]]
src=$(realpath -e -- "$2")
out=$(realpath -e -- "$(dirname -- "$4")")/$(basename -- "$4")
tmp=$(mktemp -d -- "$out.work.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
(( $(df -B1 --output=avail .|tail -1)>1073741824 ))
digest(){ sha256sum <"$1"|cut -c1-64; }
cp --reflink=auto "$src" recovery.img
[[ $(digest recovery.img) == "$3" && $(stat -c%s recovery.img) == 104857600 ]]
head -c8 recovery.img |cmp - <(printf 'ANDROID!')
# Inspect a single in-place hash descriptor before invoking verify_image.
# A custom recovery can have unsigned vbmeta. Its hash is not a trust anchor.
avbtool info_image --image recovery.img >info
bytes=$(awk '
    /^Footer version:/ {if ($NF!="1.0") bad=1;foot++}
    /^Original image size:/ {original=$4;size++}
    /^VBMeta offset:/ {offset=$3;off++}
    /^    [^ ]+.*descriptor:/ {descriptors++}
    /^    Hash descriptor:$/ {hash++}
    /^      Image Size:/ {extent=$3;ext++}
    /^      Partition Name:/ {name=$3;names++}
    /^      Hash Algorithm:/ {algorithm=$3;alg++}
    /^      Flags:/ {if ($2!="0") bad=1;flags++}
    END {
        if (bad || foot!=1 || size!=1 || off!=1 || descriptors!=1 || hash!=1 ||
            ext!=1 || names!=1 || alg!=1 || flags!=1 || name!="recovery" || algorithm!="sha256" ||
            original!=extent || offset!=original) exit 1
        print original
    }' info)
[[ $bytes =~ ^[1-9][0-9]{3,8}$ ]]
(( bytes>=4096 && bytes<=104787968 && bytes%4096==0 ))
avbtool verify_image --image recovery.img >verified
grep -Fxq "recovery: Successfully verified sha256 hash of recovery.img for image of $bytes bytes" verified
mkdir result
head -c "$bytes" recovery.img >result/recovery.prefix
prefix=$(digest result/recovery.prefix)
jq -n --arg slot "$1" --arg full "$3" --arg hash "$prefix" --argjson bytes "$bytes" '
    {schema_version:1,role:"uke-recovery-measurement",slot:$slot,partition_sha256:$full,
     partition_bytes:104857600,prefix_sha256:$hash,prefix_bytes:$bytes,flash_targets:[]}
' >result/measurement.json
(cd result;sha256sum recovery.prefix measurement.json >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
echo "Measured recovery slot $1, $bytes bytes. No device authorization."
