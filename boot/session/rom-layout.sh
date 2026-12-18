#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Generate a root layout from an independently pinned paired build.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 && $EUID != 0 && $1 =~ ^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,63}$ &&
   $4 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 ROM_ID PAIRED_DIRECTORY BUILD_SUMS SUMS_SHA256" >&2
    exit 2
}
id=$1
src=$(realpath -e -- "$2")
work=$(mktemp -d "$src/../.layout.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
[[ -f $3 && ! -L $3 && $(stat -c%s "$3") -lt 1024 ]]
cp -- "$3" "$work/sums"
cd "$work"
echo "$4  sums" | sha256sum --strict --quiet -c -
parts=(system system_ext product vendor odm)
files=("${parts[@]/%/.img}" ramdisk/init system/bin/init)
mkdir -p ramdisk system/bin
for file in "${files[@]}"; do
    [[ -f $src/$file && ! -L $src/$file ]]
    cp --reflink=always -- "$src/$file" "$file"
done
# Do not pass unvalidated filenames from a sums file to sha256sum -c.
sha256sum "${files[@]}" > measured
cmp -s sums measured
printf 'uke-root-v1 %s android17 %s %s\n' "$id" "$(awk 'NR==6{print $1}' measured)" "$(awk 'NR==7{print $1}' measured)" > layout
for part in "${parts[@]}"; do
    img=$part.img
    avbtool verify_image --image "$img" >&2
    avbtool info_image --image "$img" > info
    awk -v name="$part" -v bytes="$(stat -c%s "$img")" '
        /Hashtree descriptor:/ { count++ }
        /Version of dm-verity:/ { version=$NF }
        /Image Size:/ { size=$3 }
        /Tree Offset:/ { start=$3 }
        /Tree Size:/ { tree=$3 }
        /Data Block Size:/ { data=$4 }
        /Hash Block Size:/ { hash=$4 }
        /Hash Algorithm:/ { algo=$3 }
        /Partition Name:/ { role=$3 }
        /Flags:/ && $NF != "0" { bad++ }
        /Root Digest:/ { digest=$3 }
        /Salt:/ { salt=$2 }
        END {
            if (bad || count!=1 || version!=1 || size<8192 || size!=start ||
                bytes%4096 || size%4096 || tree%4096 || tree<=0 || start+tree>bytes ||
                data!=4096 || hash!=4096 || algo!="sha256" || role!=name ||
                digest!~/^[a-f0-9]{64}$/ || salt!~/^[a-f0-9]{64}$/) exit 1
            printf "%s %s %s %s %s %s\n", name,bytes,size,tree,digest,salt
        }' info >>layout
done
cat layout
