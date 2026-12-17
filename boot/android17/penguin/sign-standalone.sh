#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline signing request for an Android-only factory layout. The existing
# recovery is measured but never included as a flash target.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 12 || $# == 14 ]] || {
    echo "Usage: $0 V4 SUPER DTBO GEOMETRY RECOVERY_PREFIX CHILD_DIR ROOT_PUBLIC_PEM ROOT_INDEX CHILD_INDEX SLOT CHILD_BITS REQUEST_DIR" >&2
    echo "       $0 V4 SUPER DTBO GEOMETRY RECOVERY_PREFIX CHILD_DIR ROOT_PUBLIC_PEM ROOT_INDEX CHILD_INDEX SLOT CHILD_BITS REVIEWED_SHA256 HELPER SIGNED_DIR" >&2
    exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../image/axion-avb-signatures.sh"
source "$here/verity.sh"
source "$here/boot-version.sh"
v4=$(realpath -e "$1")
super=$(realpath -e "$2")
dtbo=$(realpath -e "$3")
geometry=$(realpath -e "$4")
recovery=$(realpath -e "$5")
child=$(realpath -e "$6")
public=$(realpath -e "$7")
slot=${10}
bits=${11}
[[ $slot =~ ^[ab]$ && $bits =~ ^(2048|4096)$ ]]
for index in "$8" "$9";do
    [[ $index =~ ^[1-9][0-9]{0,19}$ ]]
    [[ ${#index} -lt 20 || $index < 18446744073709551616 ]]
done
if (( $# == 14 ));then
    helper=$(realpath -e "${13}")
    [[ -x $helper && -f $helper && ${12} =~ ^[0-9a-f]{64}$ ]]
fi
out=$(realpath -e "$(dirname "${!#}")")/$(basename "${!#}")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1) > 36000000000 ))
digest() { sha256sum <"$1" |cut -d' ' -f1; }
jq -e '.product=="uke" and .partitions.super==11274289152 and
    (.partitions | all(.vbmeta_a,.vbmeta_b,.vbmeta_system_a,.vbmeta_system_b; .==131072)) and
    (.partitions | all(.recovery_a,.recovery_b; .==104857600))' "$geometry" >/dev/null
mkdir result
openssl pkey -pubin -in "$public" -pubout -out root.pem
avbtool extract_public_key --key root.pem --output root.avbpubkey
[[ $(stat -c%s root.avbpubkey) == 1032 ]]
cp "$child/vbmeta_system.img" .
verify_avb_rsa vbmeta_system.img "$bits" child.avbpubkey
avbtool info_image --image vbmeta_system.img >child.info
grep -Eq "^Rollback Index: +$9$" child.info
grep -Eq '^Rollback Index Location: +0$' child.info
awk '/Flags:/ {if($NF!="0")exit 1;f++} /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;d++}
     END {if(f!=4 || d!=3)exit 1}' child.info
awk '/Partition Name:/ {print $NF}' child.info|sort|cmp - <(printf '%s\n' product system system_ext)
[[ $(digest root.avbpubkey) != "$(digest child.avbpubkey)" ]]
"$here/standalone-leaves.sh" "$v4" "$(digest "$v4/SHA256SUMS")" "$dtbo" "$geometry" leaves
cp --reflink=auto "$v4"/{boot,init_boot,vendor_boot}.img .
cp "$dtbo" dtbo.img
sha256sum --strict --quiet -c leaves/inputs.sha256
[[ $(head -c8 "$recovery") == ANDROID! && $(stat -c%s "$recovery") -le 104787968 ]]
cp --reflink=auto "$recovery" recovery.img
recovery_hash=$(digest recovery.img)
avbtool add_hash_footer --image recovery.img --partition_name recovery --partition_size 104857600 \
    --hash_algorithm sha256 --salt "$recovery_hash" --do_not_append_vbmeta_image \
    --output_vbmeta_image recovery.descriptor
[[ $(digest recovery.img) == "$recovery_hash" ]]
slot_id=0
if [[ $slot == b ]];then slot_id=1;fi
(ulimit -f 11010048; simg2img "$super/super.img" raw.img)
[[ $(stat -c%s raw.img) == 11274289152 ]]
lpdump --slot="$slot_id" raw.img >super.txt
grep -Fxq 'Header flags: virtual_ab_device' super.txt
[[ $(grep -Fc '  Maximum size: 8317304832 bytes' super.txt) == 2 ]]
awk '/^Super partition layout:/ {exit} /^  Name:/ {print $2}' super.txt |sort |
    cmp - <(printf '%s\n' {system,system_ext,product,vendor,odm,system_dlkm,vendor_dlkm}_{a,b}|sort)
lpunpack --slot="$slot_id" raw.img .
descriptors=(--include_descriptors_from_image leaves/boot-descriptors.img --include_descriptors_from_image recovery.descriptor)
for p in system system_ext product vendor odm system_dlkm vendor_dlkm;do
    [[ -s ${p}_$slot.img ]]
    for other in a b;do
        if [[ $other != "$slot" ]];then [[ ! -s ${p}_$other.img ]];fi
    done
    mv "${p}_$slot.img" "$p.img"
    sha256sum "$p.img" >>logical.sha256
    case $p in
        system|system_ext|product) ;;
        *) descriptors+=(--include_descriptors_from_image "$p.img");;
    esac
    avbtool info_image --image "$p.img" >part.info
    if [[ $p == vendor ]];then penguin_check_boot_properties part.info vendor;fi
    awk -v p="$p" '/Flags:/ {if($NF!="0")exit 1;f++}
        /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;d++}
        /Partition Name:/ {if($NF!=p)exit 1;n++}
        /Hash Algorithm:/ {if($NF!="sha256")exit 1;h++}
        END {if(f!=2 || d!=1 || n!=1 || h!=1)exit 1}' part.info
    avbtool verify_image --image "$p.img"
    penguin_check_fec "$p.img"
done
cmp logical.sha256 "$super/logical.sha256"
avbtool verify_image --image vbmeta_system.img
{
    printf 'uke-standalone-v1\nslot=%s\nroot_index=%s\nchild_index=%s\nchain_location=1\n' "$slot" "$8" "$9"
    printf '%s  super.img\n' "$(digest "$super/super.img")"
    printf '%s  geometry.json\n' "$(digest "$geometry")"
    sha256sum root.avbpubkey child.avbpubkey vbmeta_system.img recovery.img recovery.descriptor leaves/boot-descriptors.img
    cat leaves/inputs.sha256 logical.sha256
} >result/request.txt
if (( $# == 14 ));then
    [[ $(digest result/request.txt) == "${12}" ]]
    avbtool make_vbmeta_image --algorithm SHA256_RSA4096 --key "$work/root.pem" --signing_helper "$helper" \
        --chain_partition vbmeta_system:1:child.avbpubkey --flags 0 --padding_size 4096 \
        --rollback_index "$8" --rollback_index_location 0 "${descriptors[@]}" --output vbmeta.img
    verify_avb_rsa vbmeta.img 4096 actual.avbpubkey
    cmp actual.avbpubkey root.avbpubkey
    [[ $(extract_system_chain_key vbmeta.img "$bits" embedded.avbpubkey) == 1 ]]
    cmp embedded.avbpubkey child.avbpubkey
    avbtool verify_image --image vbmeta.img --key root.pem --expected_chain_partition vbmeta_system:1:child.avbpubkey
    avbtool info_image --image vbmeta.img >root.info
    penguin_check_boot_properties root.info boot vendor
    grep -Eq "^Rollback Index: +$8$" root.info
    awk '/Flags:/ {if($NF!="0")exit 1} /Hash descriptor:/ {h++} /Hashtree descriptor:/ {t++}
        /Chain Partition descriptor:/ {c++} END{if(h!=5 || t!=4 || c!=1)exit 1}' root.info
    mv vbmeta.img vbmeta_system.img result/
    (cd result;sha256sum request.txt vbmeta.img vbmeta_system.img >SHA256SUMS)
fi
sha256sum result/request.txt
mv -Tn result "$out"
[[ ! -e result ]]
