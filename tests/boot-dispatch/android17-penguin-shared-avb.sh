#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only AVB rehearsal. The root key, signed root and all copies are temporary.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 7 && $EUID != 0 ]] || {
    echo "Usage: $0 SHARED_V4 V4_PIN LOGICAL LOGICAL_PIN RECOVERY_PREFIX RECOVERY_SHA DISPATCHER" >&2;exit 2
}
here=$(dirname "$(realpath -e "$0")")
source "$here/../../boot/android17/penguin/factory-chain.sh"
for pin in "$2" "$4" "$6";do [[ $pin =~ ^[0-9a-f]{64}$ ]];done
leaves=$(realpath -e "$1")
logical=$(realpath -e "$3")
recovery=$(realpath -e "$5")
inspector=$(realpath -e "$7")
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
[[ $(digest "$leaves/SHA256SUMS") == "$2" && $(digest "$logical/SHA256SUMS") == "$4" ]]
work=$(mktemp -d "$logical/../avb.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1)>16*1024*1024*1024 ))
cp --reflink=always "$leaves"/{boot,init_boot,vendor_boot,dtbo,boot-descriptors}.img .
cp "$leaves"/{boot.json,shared-v4.json,inputs.sha256} .
sha256sum *.img *.json inputs.sha256 |cmp - "$leaves/SHA256SUMS"
sha256sum boot.img init_boot.img vendor_boot.img dtbo.img |cmp - inputs.sha256
parts=(system system_ext product odm vendor system_dlkm vendor_dlkm vbmeta_system)
for p in "${parts[@]}";do cp --reflink=always "$logical/$p.img" .;done
cp "$logical/shared.json" .
jq -es --arg boot "$(digest boot.img)" --arg child "$(digest vbmeta_system.img)" '
    length==3 and (.[0] as $a | .[1] as $b | .[2] as $c |
        $a.role=="penguin-shared-v4" and $a.proof_only==true and $a.root_signed==false and
        $a.flash_targets==[] and $a.core_sha256==$c.core_sha256 and
        $a.release_id==$b.release_id and $a.release_id==$c.release_id and
        $b.boot_profile=="systemd-shared-v1" and $b.android_bootstrap.profile_id=="penguin-uke-senemos" and
        $a.embedded_payload_sha256==$b.android_bootstrap.payload_sha256 and
        $b.android_bootstrap.storage_admission=="uke-separate-fedora-v1" and
        $c.storage_admission==$b.android_bootstrap.storage_admission and
        $c.role=="penguin-shared-logical" and $c.input_sha256==$b.android_bootstrap.input_manifest_sha256 and
        $c.boot_sha256==$boot and $b.boot.boot_sha256==$boot and
        $b.android_bootstrap.vbmeta_system_sha256==$child and $c.vbmeta_system_sha256==$child)' \
    shared-v4.json boot.json shared.json >/dev/null
{ printf '%s.img\n' "${parts[@]}" |sort|xargs sha256sum;sha256sum shared.json; }|cmp - "$logical/SHA256SUMS"
cp --reflink=auto "$recovery" recovery.img
[[ $(head -c8 recovery.img) == ANDROID! && $(stat -c%s recovery.img) -le 104787968 && $(digest recovery.img) == "$6" ]]
avbtool add_hash_footer --image recovery.img --partition_name recovery --partition_size 104857600 \
    --hash_algorithm sha256 --salt "$6" --do_not_append_vbmeta_image --output_vbmeta_image recovery.descriptor
[[ $(digest recovery.img) == "$6" ]]
avbtool verify_image --image boot-descriptors.img
avbtool verify_image --image vbmeta_system.img
avbtool info_image --image vbmeta_system.img >child.info
bits=$(sed -nE 's/^Algorithm: +SHA256_RSA(2048|4096)$/\1/p' child.info)
[[ $bits == 2048 || $bits == 4096 ]]
verify_avb_rsa vbmeta_system.img "$bits" child.avbpubkey
awk '/Flags:/ && $NF!="0"{exit 1} /Partition Name:/{print $NF}' child.info|sort|cmp - <(printf '%s\n' product system system_ext)
includes=()
for leaf in boot-descriptors.img recovery.descriptor vendor.img odm.img system_dlkm.img vendor_dlkm.img;do
    includes+=(--include_descriptors_from_image "$leaf")
done
# Non-deployable index for this disposable chain only. Never use device keys.
openssl genrsa -out guest.pem 4096 2>key.log
avbtool extract_public_key --key guest.pem --output guest.avbpubkey
openssl pkey -in guest.pem -pubout -out guest.pub
avbtool make_vbmeta_image --algorithm SHA256_RSA4096 --key guest.pem --rollback_index 1 \
    --chain_partition vbmeta_system:1:child.avbpubkey --flags 0 --padding_size 4096 \
    "${includes[@]}" --output vbmeta.img
unlink guest.pem
verify_avb_rsa vbmeta.img 4096 actual.avbpubkey
cmp guest.avbpubkey actual.avbpubkey
[[ $(extract_system_chain_key vbmeta.img "$bits" embedded.avbpubkey) == 1 ]]
cmp embedded.avbpubkey child.avbpubkey
avbtool info_image --image vbmeta.img >root.info
penguin_check_boot_properties root.info boot vendor
awk '/Flags:/ && $NF!="0"{exit 1} /Hash descriptor:/{h++} /Hashtree descriptor:/{t++}
     /Chain Partition descriptor:/{c++} END{if(h!=5 || t!=4 || c!=1)exit 1}' root.info
awk '/Partition Name:/{print $NF}' root.info |sort|cmp - <(
    printf '%s\n' boot dtbo init_boot odm recovery system_dlkm vbmeta_system vendor vendor_boot vendor_dlkm)
avbtool verify_image --image vbmeta.img --key guest.pub --expected_chain_partition vbmeta_system:1:child.avbpubkey
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/android17-penguin-version.cpp" -lcrypto -o check
./check vbmeta.img
uke_avb_structure vbmeta.img >handoff
uke_avb_structure vbmeta_system.img >>handoff
sum=$(avbtool calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256)
[[ $(digest handoff) == "$sum" ]]
bytes=$(stat -c%s handoff)
echo 'senemos.boot=shared-v1 senemos.android_handoff=valid' >cmdline
printf 'androidboot.vbmeta.hash_alg = "sha256"\nandroidboot.vbmeta.size = "%s"\nandroidboot.vbmeta.digest = "%s"\n' \
    "$bytes" "$sum" >config
check=("$inspector" --check-android-avb-handoff vbmeta.img vbmeta_system.img cmdline)
"${check[@]}" config
sed "s/$sum/$(printf '%064d' 0)/" config >wrong
if "${check[@]}" wrong 2>refusal;then exit 1;fi
grep -Fq 'Android vbmeta differs from the running boot handoff' refusal
echo "PASS guest root, signed child and $bytes-byte shared handoff, rejected stale boot digest"
