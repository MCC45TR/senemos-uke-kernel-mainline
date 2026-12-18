#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Commit to a selected shared slot and a measured recovery.
# Never write a partition or convert offline evidence into flash authorization.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $EUID != 0 && ( $# == 12 || $# == 14 ) ]] || {
    echo "Usage: $0 SUPER SUPER_PIN GEOMETRY SLOT V4 LOGICAL MEASURED_RECOVERY MEASUREMENT_PIN ROOT_PUBLIC ROOT_INDEX CHILD_INDEX [REVIEWED_SHA HELPER] NEW_DIR" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
# shellcheck disable=SC1091
source "$here/factory-chain.sh"
# shellcheck disable=SC1091
source "$here/verity.sh"
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
slot=$4
[[ $slot =~ ^[ab]$ && $2 =~ ^[0-9a-f]{64}$ && $8 =~ ^[0-9a-f]{64}$ ]]
for index in "${10}" "${11}"; do
    # Use decimal string ordering beyond the signed shell arithmetic range.
    # shellcheck disable=SC2071
    [[ $index =~ ^[1-9][0-9]{0,19}$ && ( ${#index} -lt 20 || $index < 18446744073709551616 ) ]]
done
if (( $# == 14 )); then
    helper=$(realpath -e "${13}")
    [[ -f $helper && -x $helper && ${12} =~ ^[0-9a-f]{64}$ ]]
fi
out=$(realpath -e "$(dirname "${!#}")")/$(basename "${!#}")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
(( $(df -B1 --output=avail "$work"|tail -1)>40*1024*1024*1024 ))
for dir in "$1" "$5" "$6"; do [[ -d $dir && ! -L $dir ]]; done
snapshot(){
    [[ -f $1 && ! -L $1 ]]
    cp --reflink=auto -- "$1" "$work/$2"
}
snapshot "$1/SHA256SUMS" super.sha256
[[ $(digest "$work/super.sha256") == "$2" ]] || { echo 'Unreviewed super' >&2;exit 1; }
snapshot "$3" geometry.json
[[ -d $7 && ! -L $7 ]]
snapshot "$7/recovery.prefix" recovery.prefix
snapshot "$7/measurement.json" measurement.json
(cd "$work"; sha256sum recovery.prefix measurement.json >recovery.sha256)
prefix=$(digest "$work/recovery.prefix")
bytes=$(stat -c%s "$work/recovery.prefix")
if [[ $(digest "$work/recovery.sha256") != "$8" || $(head -c8 "$work/recovery.prefix") != ANDROID! ||
      $bytes -gt 104787968 ]] || ! jq -es --arg slot "$slot" --arg sha "$prefix" --argjson n "$bytes" '
        length==1 and (.[0] | .schema_version==1 and .role=="uke-recovery-measurement" and
        .slot==$slot and .partition_bytes==104857600 and .prefix_bytes==$n and .prefix_sha256==$sha and
        (.partition_sha256|test("^[0-9a-f]{64}$")) and .flash_targets==[])' "$work/measurement.json" >/dev/null; then
    echo 'Recovery mismatch' >&2
    exit 1
fi
mv "$work/recovery.prefix" "$work/recovery.img"
openssl pkey -pubin -in "$9" -pubout -out "$work/root.pem"
for name in super.img layout.txt logical.sha256 shared-super.json; do snapshot "$1/$name" "$name"; done
for name in boot.img dtbo.img init_boot.img vendor_boot.img boot-descriptors.img boot.json shared-v4.json inputs.sha256; do
    snapshot "$5/$name" "$name"
done
snapshot "$6/shared.json" shared.json
snapshot "$6/vbmeta_system.img" vbmeta_system.img
cd "$work"
bash "$here/shared-layout.sh" shared-super.json layout.txt logical.sha256 "$slot" ||
    { echo 'Shared slot mismatch' >&2;exit 1; }
jq -es --arg s "$slot" 'length==1 and .[0].product=="uke" and (.[0].partitions |
    .super==11274289152 and .["vbmeta_"+$s]==131072 and .["vbmeta_system_"+$s]==131072 and
    .["boot_"+$s]==100663296 and .["recovery_"+$s]==104857600 and .["dtbo_"+$s]==25165824 and
    .["init_boot_"+$s]==8388608 and .["vendor_boot_"+$s]==100663296)' geometry.json >/dev/null
sha256sum boot.img init_boot.img vendor_boot.img dtbo.img |cmp - inputs.sha256
sha256sum boot-descriptors.img boot.img dtbo.img init_boot.img vendor_boot.img boot.json shared-v4.json inputs.sha256 >v4.sha256
jq -es --arg s "$slot" --arg v "$(digest v4.sha256)" --arg geom "$(digest geometry.json)" \
    --arg b "$(digest boot.img)" --arg c "$(digest vbmeta_system.img)" '
    select(length==4) | .[0] as $m | .[1] as $v4 | .[2] as $r | .[3] as $boot |
    select($m.role=="penguin-shared-super" and $m.proof_only==true and
        $m.flash_targets==[] and $m.storage_admission=="uke-separate-fedora-v1" and
        $m.geometry_sha256==$geom and $m.expanded_bytes==11274289152) | $m.slots[] | select(.slot==$s) |
    select(.v4_pin==$v and .boot_sha256==$b and .vbmeta_system_sha256==$c and
        .core_sha256==$v4.core_sha256 and .release_id==$v4.release_id and
        $v4.geometry_sha256==$geom and $v4.role=="penguin-shared-v4" and
        $v4.root_signed==false and $v4.proof_only==true and $v4.flash_targets==[] and
        .logical_bytes==$r.logical_bytes and .core_sha256==$r.core_sha256 and
        .release_id==$r.release_id and .release_id==$boot.release_id and
        $r.role=="penguin-shared-logical" and $r.boot_sha256==$b and $r.vbmeta_system_sha256==$c and
        $r.storage_admission==$m.storage_admission and $boot.boot.boot_sha256==$b and
        $boot.boot_profile=="systemd-shared-v1" and ($boot.android_bootstrap |
        .storage_admission==$m.storage_admission and .profile_id=="penguin-uke-senemos" and
        .input_manifest_sha256==$r.input_sha256 and .vbmeta_system_sha256==$c and
        .payload_sha256==$v4.embedded_payload_sha256 and .persist_block_readonly==true and
        .metadata_encryption=="wrappedkey_v0" and .device=="uke" and .android_api==37))' \
    shared-super.json shared-v4.json shared.json boot.json >slot.json || { echo 'Shared slot mismatch' >&2;exit 1; }
avbtool extract_public_key --key root.pem --output root.avbpubkey
[[ $(stat -c%s root.avbpubkey) == 1032 ]]
avbtool info_image --image vbmeta_system.img >child.info
bits=$(sed -nE 's/^Algorithm: +SHA256_RSA(2048|4096)$/\1/p' child.info)
[[ $bits == 2048 || $bits == 4096 ]]
verify_avb_rsa vbmeta_system.img "$bits" child.avbpubkey
[[ $(digest root.avbpubkey) != "$(digest child.avbpubkey)" ]]
grep -Eq "^Rollback Index: +${11}$" child.info || { echo 'Child index mismatch' >&2;exit 1; }
grep -Eq '^Rollback Index Location: +0$' child.info
awk '/Flags:/ && $NF!="0"{exit 1} /descriptor:/ && !/Hashtree descriptor:/{exit 1}
     /Partition Name:/{print $NF}' child.info |sort |cmp - <(printf '%s\n' product system system_ext)
sha256sum super.img layout.txt logical.sha256 shared-super.json |cmp - super.sha256
(ulimit -f 11010048; simg2img super.img raw)
[[ $(stat -c%s raw) == 11274289152 ]]
lpdump --slot=0 raw |cmp - layout.txt
for n in 1 2;do lpdump --slot="$n" raw |tail -n+2 |cmp - <(tail -n+2 layout.txt);done
grep -Fxq 'Header flags: virtual_ab_device' layout.txt
grep -Fxq 'Metadata slot count: 3' layout.txt
n=0
if [[ $slot == b ]];then n=1;fi
parts=(system system_ext product vendor odm system_dlkm vendor_dlkm)
for p in "${parts[@]}"; do
    name=${p}_$slot
    lpunpack --slot="$n" --partition="$name" raw . >unpack.log 2>&1
    sha256sum "$name.img" >>selected.sha256
    mv "$name.img" "$p.img"
done
grep "_${slot}[.]img$" logical.sha256 |cmp - selected.sha256
sha256sum odm.img product.img system.img system_dlkm.img system_ext.img vbmeta_system.img vendor.img vendor_dlkm.img shared.json >logical-input.sha256
[[ $(digest logical-input.sha256) == "$(jq -er .logical_pin slot.json)" ]]
avbtool verify_image --image boot-descriptors.img
avbtool verify_image --image vbmeta_system.img
avbtool add_hash_footer --image recovery.img --partition_name recovery --partition_size 104857600 \
    --hash_algorithm sha256 --salt "$prefix" --do_not_append_vbmeta_image --output_vbmeta_image recovery.descriptor
[[ $(digest recovery.img) == "$prefix" ]]
mkdir result
{
    printf 'uke-shared-offline-v1\nslot=%s\nroot_index=%s\nchild_index=%s\nchain_location=1\n' "$slot" "${10}" "${11}"
    sha256sum super.sha256 recovery.sha256 geometry.json v4.sha256 logical-input.sha256 slot.json
    sha256sum root.avbpubkey child.avbpubkey vbmeta_system.img recovery.img recovery.descriptor boot-descriptors.img
    cat inputs.sha256 selected.sha256
} >result/request.txt
if (( $# == 14 )); then
    [[ $(digest result/request.txt) == "${12}" ]] || { echo 'Request differs from review' >&2;exit 1; }
fi
includes=(--include_descriptors_from_image boot-descriptors.img --include_descriptors_from_image recovery.descriptor)
for p in "${parts[@]}"; do
    avbtool info_image --image "$p.img" >part.info
    awk -v p="$p" '/Flags:/ && $NF!="0"{exit 1}
        /descriptor:/ {if(!/Hashtree descriptor:/)exit 1;d++}
        /Partition Name:/ {if($NF!=p)exit 1;n++}
        /Hash Algorithm:/ {if($NF!="sha256")exit 1;h++}
        END {if(d!=1 || n!=1 || h!=1)exit 1}' part.info
    avbtool verify_image --image "$p.img"
    penguin_check_fec "$p.img"
    case $p in
        system|system_ext|product) ;;
        *) includes+=(--include_descriptors_from_image "$p.img");;
    esac
done
if (( $# == 14 )); then
    avbtool make_vbmeta_image --algorithm SHA256_RSA4096 --key "$work/root.pem" --signing_helper "$helper" \
        --chain_partition vbmeta_system:1:child.avbpubkey --flags 0 --padding_size 4096 \
        --rollback_index "${10}" --rollback_index_location 0 "${includes[@]}" --output vbmeta.img
    verify_avb_rsa vbmeta.img 4096 actual.avbpubkey
    cmp actual.avbpubkey root.avbpubkey
    [[ $(extract_system_chain_key vbmeta.img "$bits" embedded.avbpubkey) == 1 ]]
    cmp embedded.avbpubkey child.avbpubkey
    avbtool verify_image --image vbmeta.img --key root.pem --expected_chain_partition vbmeta_system:1:child.avbpubkey
    avbtool info_image --image vbmeta.img >root.info
    penguin_check_boot_properties root.info boot vendor
    grep -Eq "^Rollback Index: +${10}$" root.info
    grep -Eq '^Rollback Index Location: +0$' root.info
    awk '/Flags:/ && $NF!="0"{exit 1} /Hash descriptor:/{h++} /Hashtree descriptor:/{t++}
         /Chain Partition descriptor:/{c++} END{if(h!=5 || t!=4 || c!=1)exit 1}' root.info
    awk '/Partition Name:/{print $NF}' root.info |sort|cmp - <(
        printf '%s\n' boot dtbo init_boot odm recovery system_dlkm vbmeta_system vendor vendor_boot vendor_dlkm)
    uke_avb_structure vbmeta.img >handoff
    uke_avb_structure vbmeta_system.img >>handoff
    [[ $(digest handoff) == "$(avbtool calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256)" ]]
    mv vbmeta.img vbmeta_system.img result/
    (cd result;sha256sum request.txt vbmeta.img vbmeta_system.img >SHA256SUMS)
fi
sha256sum result/request.txt
mv -Tn result "$out"
[[ ! -e result ]]
