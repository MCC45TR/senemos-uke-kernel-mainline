#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline PenguinOS framework signing. Only the configured helper signs.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 7 ]] || {
    echo "Usage: ${0##*/} PRODUCT_OUT FRAMEWORK_SHA256 PUBLIC_PEM AVBPUBKEY_SHA256 ROLLBACK_INDEX SIGNING_HELPER NEW_DIR" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../image/axion-avb-signatures.sh"
source "$here/verity.sh"
product=$(realpath -e "$1")
pin=$2
key=$4
index=$5
helper=$(realpath -e "$6")
out=$(realpath -e "$(dirname "$7")")/$(basename "$7")
[[ ! -e $out && ! -L $out && -f $helper && -x $helper && -f $3 && ! -L $3 ]]
[[ $pin =~ ^[a-f0-9]{64}$ && $key =~ ^[a-f0-9]{64}$ && $index =~ ^[1-9][0-9]{0,19}$ ]]
[[ ${#index} -lt 20 || $index < 18446744073709551616 ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum <"$1" | cut -d' ' -f1; }
fail() { echo "PenguinOS child refused at $1" >&2;exit 1; }
openssl pkey -pubin -in "$3" -pubout -out "$work/public.pem"
cd "$work"
avbtool extract_public_key --key public.pem --output approved.avbpubkey
[[ $(digest approved.avbpubkey) == "$key" ]] || fail key
case $(stat -c%s approved.avbpubkey) in
    520) bits=2048 ;;
    1032) bits=4096 ;;
    *) fail algorithm ;;
esac
[[ -f $product/framework.sha256 && ! -L $product/framework.sha256 ]]
[[ $(stat -c%s "$product/framework.sha256") == 236 ]]
head -c 236 "$product/framework.sha256" >framework.sha256
[[ $(digest framework.sha256) == "$pin" ]] || fail receipt
parts=(system system_ext product)
total=0
for part in "${parts[@]}";do
    img=$product/$part.img
    [[ -s $img && -f $img && ! -L $img ]]
    size=$(stat -c%s "$img")
    (( size % 4096 == 0 && size <= 8317304832 ))
    total=$((total+size))
done
(( total <= 8317304832 && $(df -B1 --output=avail .|tail -1) > total+2147483648 ))
# Never interpret filenames supplied by a receipt. Sign only private copies.
cp --reflink=auto --sparse=always "$product"/{system,system_ext,product}.img .
verify_inputs() {
    [[ $(digest framework.sha256) == "$pin" ]] || fail receipt
    sha256sum system.img system_ext.img product.img | cmp -s - framework.sha256 || fail images
}
verify_inputs
descriptors=()
for part in "${parts[@]}";do
    img=$part.img
    [[ $(od -An -N4 -tx4 "$img" |tr -d ' ') != ed26ff3a ]] || fail sparse
    avbtool info_image --image "$img" >info
    awk -v p="$part" '
        /Flags:/ {if ($NF!="0") exit 1; flags++}
        /descriptor:/ {if (!/Hashtree descriptor:/) exit 1; trees++}
        /Partition Name:/ {if ($NF!=p) exit 1; names++}
        /Hash Algorithm:/ {if ($NF!="sha256") exit 1; hashes++}
        END {if(flags!=2 || trees!=1 || names!=1 || hashes!=1)exit 1}' info || fail descriptors
    grep -Fxq "    Prop: com.android.build.$part.os_version -> '17'" info || fail version
    avbtool verify_image --image "$img" >"$part.log" || fail hashtree
    penguin_check_fec "$img"
    descriptors+=(--include_descriptors_from_image "$img")
done
debugfs -R 'cat /system/build.prop' system.img >props 2>debugfs.log
for prop in ro.product.system.device=uke ro.build.version.sdk=37 ro.build.version.release=17;do
    grep -Fxq "$prop" props || fail product
done
# The root chain descriptor, not the child header, selects rollback
# location 1 in the SM8635 board recipe.
avbtool make_vbmeta_image --algorithm "SHA256_RSA$bits" --key "$work/public.pem" \
    --signing_helper "$helper" --flags 0 --padding_size 4096 \
    --rollback_index "$index" --rollback_index_location 0 \
    "${descriptors[@]}" --output vbmeta_system.img
verify_inputs
child=vbmeta_system.img
verify_avb_rsa "$child" "$bits" embedded.avbpubkey >verified
cmp approved.avbpubkey embedded.avbpubkey
avbtool verify_image --key public.pem --image "$child" >verified-images
avbtool info_image --image "$child" >signed-info
grep -Eq "^Rollback Index: +$index$" signed-info
grep -Eq '^Rollback Index Location: +0$' signed-info
awk '/Flags:/ {if ($NF!="0") exit 1; n++} END{if(n!=4)exit 1}' signed-info
awk '/Partition Name:/ {print $NF}' signed-info |sort |cmp - <(printf '%s\n' product system system_ext)
mkdir result
jq -n --arg digest "$(digest "$child")" --arg key "$key" --arg pin "$pin" \
    --arg index "$index" --arg algorithm "SHA256_RSA$bits" \
    '{scope:"penguin-uke-framework-child",framework_sha256:$pin,vbmeta_system_sha256:$digest,
      avbpubkey_sha256:$key,algorithm:$algorithm,rollback_index:$index,chain_location:1}' >result/child.json
mv "$child" framework.sha256 result/
(cd result;sha256sum vbmeta_system.img framework.sha256 child.json >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
