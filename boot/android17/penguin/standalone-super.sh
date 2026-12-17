#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Assemble and read back one factory-style virtual A/B super on the PC.
# This replaces the whole super device. Never use for an in-place update.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 ]] || {
    echo "Usage: $0 DEV MODULES PRODUCT_OUT GEOMETRY SLOT NEW_OUTPUT" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
source "$here/verity.sh"
dev=$(realpath -e "$1")
modules=$(realpath -e "$2")
product=$(realpath -e "$3")
geometry=$(realpath -e "$4")
slot=$5
out=$(realpath -e "$(dirname "$6")")/$(basename "$6")
[[ ! -e $out && ! -L $out && $slot =~ ^[ab]$ ]]
grep -Fxq 'boot_profile=penguin-standalone-v4' "$modules/senemos.txt"
jq -e '.product=="uke" and .partitions.super==11274289152' "$geometry" >/dev/null
[[ $(df -B1 --output=avail "$(dirname "$out")"|tail -1) -gt 51539607552 ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir result readback
(cd "$product"
 sha256sum system.img system_ext.img product.img|cmp - framework.sha256
 sha256sum vendor.img odm.img vendor-storage.json|cmp - vendor.sha256)
bash "$here/verify-storage.sh" --qtee "$product" >storage.json
cmp storage.json "$product/vendor-storage.json"
parts=(system system_ext product vendor odm system_dlkm vendor_dlkm)
lp=()
for suffix in a b;do lp+=(-g "xiaomi_dynamic_partitions_$suffix:8317304832");done
total=0
for part in "${parts[@]}";do
    img=$part.img
    case $part in
        system_dlkm|vendor_dlkm)
            flags=()
            if [[ $part == system_dlkm ]];then flags+=(--system);fi
            bash "$here/vendor-dlkm.sh" "${flags[@]}" "$dev" "$modules" "$product" "raw-$part"
            penguin_dlkm_footer "$part" "raw-$part/$img"
            ;;
        *)
            src=$product/$img
            [[ -s $src && -f $src && ! -L $src ]]
            if [[ $(od -An -N4 -tx4 "$src"|tr -d ' ') == ed26ff3a ]];then
                (ulimit -f 8122368; simg2img "$src" "$img")
            else
                cp --reflink=auto --sparse=always "$src" "$img"
            fi
            avbtool info_image --image "$img" |awk -v p="$part" '
                /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;d++}
                /Partition Name:/ {if($NF!=p)exit 1;n++}
                /Hash Algorithm:/ {if($NF!="sha256")exit 1;h++}
                /Flags:/ {if($NF!="0")exit 1;f++}
                END {if(d!=1 || n!=1 || h!=1 || f!=2)exit 1}'
            avbtool verify_image --image "$img"
            penguin_check_fec "$img"
            ;;
    esac
    bytes=$(stat -c%s "$img")
    total=$((total+bytes))
    (( bytes>0 && bytes%4096==0 && total<=8317304832 ))
    for suffix in a b;do
        size=0
        if [[ $suffix == "$slot" ]];then size=$bytes;fi
        lp+=(-p "${part}_$suffix:readonly:$size:xiaomi_dynamic_partitions_$suffix")
    done
    lp+=(-i "${part}_$slot=$img")
    sha256sum "$img" >>result/logical.sha256
done
lpmake -F -S --virtual-ab -d 11274289152 -m 65536 -s 3 "${lp[@]}" -o result/super.img
simg2img result/super.img raw.img
[[ $(stat -c%s raw.img) == 11274289152 ]]
index=0
if [[ $slot == b ]];then index=1;fi
lpdump --slot="$index" raw.img >result/super.txt
grep -Fxq '  Size: 11274289152 bytes' result/super.txt
[[ $(grep -Fc '  Maximum size: 8317304832 bytes' result/super.txt) == 2 ]]
lpunpack --slot="$index" raw.img readback
for part in "${parts[@]}";do
    cmp "$part.img" "readback/${part}_$slot.img"
    for suffix in a b;do
        if [[ $suffix != "$slot" ]];then [[ ! -s readback/${part}_$suffix.img ]];fi
    done
done
mv system_dlkm.img vendor_dlkm.img result/
(cd result;sha256sum super.img super.txt logical.sha256 system_dlkm.img vendor_dlkm.img >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
