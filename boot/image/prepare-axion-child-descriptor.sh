#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extract only the system hashtree record. Its build properties are already
# part of the December child and must not be duplicated by avbtool.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 ]] || { echo "Usage: ${0##*/} AVBTOOL STOCK_CHILD SYSTEM_IMG SYSTEM_VERITY_ROOT NEW_DESCRIPTOR" >&2; exit 64; }
tool=$(realpath -e -- "$1")
stock=$2
image=$3
root=$4
[[ -x $tool && -f $stock && ! -L $stock && -f $image && ! -L $image && ! -L $5 && ! -e $5 ]]
[[ $root =~ ^[a-f0-9]{64}$ && ! $root =~ ^0+$ ]]
[[ $(stat -c %s "$image") == 790134784 && $(stat -c %s "$stock") == 4096 ]]
[[ $(sha256sum < "$stock" | cut -d ' ' -f1) == 599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be ]]
work=$(mktemp -d -- "$5.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
"$tool" verify_image --image "$image" > "$work/tree.log"
"$tool" extract_vbmeta_image --image "$image" --output "$work/sidecar"
sidecar=$work/sidecar
[[ $(stat -c %s "$sidecar") == 832 && $(head -c 4 "$sidecar") == AVB0 ]]
words() { od -An --endian=big -v -t u"$1" -j "$2" -N "$3" "$sidecar" | xargs; }
[[ $(words 4 4 28) == '1 0 0 0 0 576 0' ]]
[[ $(words 8 96 32) == '0 560 0 0' && $(words 8 256 16) == '1 240' ]]
# Check the entire expected descriptor including salt, FEC and flags.
dd if="$stock" iflag=skip_bytes,count_bytes skip=1752 count=256 of="$work/expected" status=none
old=$(dd if="$work/expected" iflag=skip_bytes,count_bytes skip=218 count=32 status=none | xxd -p -c32)
[[ $old == d611d0410b0b45ff2da4c26d2b0c406fd6a6061752d57f9f1e3e3c561d4163f8 && $old != "$root" ]]
printf '%s' "$root" | xxd -r -p | dd of="$work/expected" bs=1 seek=218 conv=notrunc status=none
dd if="$sidecar" iflag=skip_bytes,count_bytes skip=256 count=256 status=none | cmp - "$work/expected"
printf '%016x' 256 | xxd -r -p | dd of="$sidecar" bs=1 seek=104 conv=notrunc status=none
"$tool" info_image --image "$sidecar" > "$work/info"
[[ $(grep -c '^    [^ ]' "$work/info") == 1 ]]
grep -Eq '^ +Partition Name: +system$' "$work/info"
grep -Eq "^ +Root Digest: +$root$" "$work/info"
mv -T --no-clobber -- "$sidecar" "$5"
[[ ! -e $sidecar ]]
