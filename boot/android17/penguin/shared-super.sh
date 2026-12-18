#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Assemble a new offline shared-kernel super with one or both slots populated.
# No in-place update, root signing, firmware or physical device operations.
set -Eeuo pipefail
umask 077
export LC_ALL=C
single=
if [[ ${1:-} == --single ]];then
    [[ ${2:-} =~ ^[ab]$ ]] || exit 2
    single=$2
    shift 2
fi
[[ $EUID != 0 && ( ( -z $single && $# == 10 ) || ( -n $single && $# == 6 ) ) ]] || {
    echo "Usage: $0 GEOMETRY A_LOGICAL A_PIN A_V4 A_V4_PIN B_LOGICAL B_PIN B_V4 B_V4_PIN NEW_OUTPUT" >&2
    echo "       $0 --single a|b GEOMETRY LOGICAL PIN V4 V4_PIN NEW_OUTPUT" >&2
    exit 2
}
here=$(dirname "$(realpath -e "$0")")
source "$here/boot-version.sh"
capacity=11274289152
limit=8317304832
parts=(system system_ext product vendor odm system_dlkm vendor_dlkm)
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
out=$(realpath -e "$(dirname "${!#}")")/$(basename "${!#}")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
(( $(df -B1 --output=avail "$work"|tail -1)>40*1024*1024*1024 ))
[[ -f $1 && ! -L $1 ]]
cp "$1" "$work/geometry.json"
geometry=$(digest "$work/geometry.json")
jq -es --argjson bytes "$capacity" 'length==1 and .[0].product=="uke" and
    (.[0].partitions | .super==$bytes and .vbmeta_system_a==131072 and .vbmeta_system_b==131072 and
    .boot_a==100663296 and .boot_b==100663296)' "$work/geometry.json" >/dev/null
declare -a layout=() images=()
declare -A sizes=()
slot_inputs(){
    local slot=$1 src=$2 pin=$3 v4=$4 bootpin=$5 p f bytes total=0
    [[ $pin =~ ^[a-f0-9]{64}$ && $bootpin =~ ^[a-f0-9]{64}$ ]]
    mkdir -p "$work/$slot/boot-set"
    for f in SHA256SUMS shared.json vbmeta_system.img "${parts[@]/%/.img}";do
        [[ -f $src/$f && ! -L $src/$f ]]
        cp --reflink=always "$src/$f" "$work/$slot/$f"
    done
    for f in SHA256SUMS boot.json shared-v4.json inputs.sha256 {boot,dtbo,vendor_boot,init_boot,boot-descriptors}.img;do
        [[ -f $v4/$f && ! -L $v4/$f ]]
        cp --reflink=always "$v4/$f" "$work/$slot/boot-set/$f"
    done
    pushd "$work/$slot" >/dev/null
    [[ $(digest SHA256SUMS) == "$pin" && $(digest boot-set/SHA256SUMS) == "$bootpin" ]] ||
        { echo "Wrong input pin for slot $slot" >&2;exit 1; }
    for f in shared.json boot-set/{boot,shared-v4}.json;do
        (( $(stat -c%s "$f") <= 65536 ))
        jq -es 'length==1 and (.[0]|type=="object")' "$f" >/dev/null
    done
    sha256sum -- *.img shared.json |cmp - SHA256SUMS
    (cd boot-set
     sha256sum -- *.img *.json inputs.sha256 |cmp - SHA256SUMS
     sha256sum boot.img init_boot.img vendor_boot.img dtbo.img |cmp - inputs.sha256
     avbtool verify_image --image boot-descriptors.img
     avbtool info_image --image boot-descriptors.img >info
     penguin_check_boot_properties info boot)
    layout+=(-g "xiaomi_dynamic_partitions_$slot:$limit")
    for p in "${parts[@]}";do
        bytes=$(stat -c%s "$p.img")
        total=$((total+bytes))
        ((bytes>0 && bytes%4096==0 && total<=limit))
        sizes[${p}_$slot]=$bytes
        layout+=(-p "${p}_$slot:readonly:$bytes:xiaomi_dynamic_partitions_$slot")
        images+=(-i "${p}_$slot=$slot/$p.img")
    done
    (( $(stat -c%s vbmeta_system.img)<=8192 ))
    jq -es --arg geom "$geometry" --arg boot "$(digest boot-set/boot.img)" --arg child "$(digest vbmeta_system.img)" \
        --argjson bytes "$total" --arg slot "$slot" --arg logical "$pin" --arg v4 "$bootpin" '
        select(length==3) | .[0] as $r | .[1] as $m | .[2] as $v |
        select($r.role=="penguin-shared-logical" and $r.schema_version==1 and
            $v.role=="penguin-shared-v4" and $v.schema_version==1 and $v.geometry_sha256==$geom and
            $v.proof_only==true and $v.flash_targets==[] and $v.root_signed==false and
            $v.core_sha256==$r.core_sha256 and $v.release_id==$r.release_id and
            $v.embedded_payload_sha256==$m.android_bootstrap.payload_sha256 and
            $m.boot_profile=="systemd-shared-v1" and $m.architecture=="aarch64" and $m.boot.boot_bytes==100663296 and
            $m.android_bootstrap.persist_block_readonly==true and $m.android_bootstrap.metadata_encryption=="wrappedkey_v0" and
            $m.android_bootstrap.missing_android_config==[] and
            $m.boot.external_ramdisk_bytes==0 and $m.android_bootstrap.profile_id=="penguin-uke-senemos" and
            $m.android_bootstrap.device=="uke" and $m.android_bootstrap.android_api==37 and
            $r.storage_admission=="uke-separate-fedora-v1" and $r.storage_admission==$m.android_bootstrap.storage_admission and
            $r.release_id==$m.release_id and $r.release_id==$m.android_bootstrap.release_id and
            $r.logical_bytes==$bytes and $r.vbmeta_system_sha256==$child and $child==$m.android_bootstrap.vbmeta_system_sha256 and
            $r.input_sha256==$m.android_bootstrap.input_manifest_sha256 and
            $r.boot_sha256==$boot and $m.boot.boot_sha256==$boot and
            all($r.core_sha256,$r.input_sha256,$r.vendor_receipt_sha256;test("^[a-f0-9]{64}$"))) |
        {slot:$slot,logical_pin:$logical,v4_pin:$v4,release_id:$r.release_id,core_sha256:$r.core_sha256,
         boot_sha256:$boot,vbmeta_system_sha256:$child,logical_bytes:$bytes}' \
        shared.json boot-set/boot.json boot-set/shared-v4.json >slot.json ||
        { echo "Shared boot and logical images disagree for slot $slot" >&2;exit 1; }
    avbtool verify_image --image vbmeta_system.img
    for p in vendor odm system_dlkm vendor_dlkm;do avbtool verify_image --image "$p.img";done
    echo "Matched slot $slot boot and logical images ($total bytes)"
    popd >/dev/null
}
empty=
records=()
for slot in a b;do
    if [[ -n $single && $slot != "$single" ]];then
        empty=$slot
        layout+=(-g "xiaomi_dynamic_partitions_$slot:$limit")
        for p in "${parts[@]}";do
            layout+=(-p "${p}_$slot:readonly:0:xiaomi_dynamic_partitions_$slot")
        done
        continue
    fi
    if [[ $slot == a || -n $single ]];then
        slot_inputs "$slot" "$2" "$3" "$4" "$5"
    else
        slot_inputs b "$6" "$7" "$8" "$9"
    fi
    records+=("$slot/slot.json")
done
cd "$work"
mkdir result
lpmake -F -S --virtual-ab -d "$capacity" -m 65536 -s 3 "${layout[@]}" "${images[@]}" -o result/super.img >make.log
[[ $(od -An -N4 -tx1 result/super.img |tr -d ' ') == 3aff26ed ]]
(ulimit -f $((capacity/1024)); simg2img result/super.img raw)
[[ $(stat -c%s raw) == "$capacity" ]]
lpdump --slot=0 raw >result/layout.txt
for n in 1 2;do lpdump --slot="$n" raw |tail -n+2 |cmp - <(tail -n+2 result/layout.txt);done
grep -Fxq 'Header flags: virtual_ab_device' result/layout.txt
grep -Fxq 'Metadata slot count: 3' result/layout.txt
grep -Fxq '  First sector: 2048' result/layout.txt
grep -Fxq "  Size: $capacity bytes" result/layout.txt
[[ $(grep -Fxc "  Maximum size: $limit bytes" result/layout.txt) == 2 ]]
awk '/^  Name: /{p=$2} /^  Group: /{g=$2} /^  Attributes: /{print p,g,$2}' result/layout.txt >groups
awk '/^super: /{sub(/:$/,"",$4);print $5,$2,$4}' result/layout.txt >extents
next=2048
exec 8<extents
for slot in a b;do
    n=0
    if [[ $slot == b ]];then n=1;fi
    for p in "${parts[@]}";do
        name=${p}_$slot
        echo "$name xiaomi_dynamic_partitions_$slot readonly" >>expected
        if [[ $slot == "$empty" ]];then
            lpunpack --slot="$n" --partition="$name" raw . >unpack.log 2>&1
            [[ -f $name.img && ! -s $name.img ]]
            unlink "$name.img"
            continue
        fi
        read -r label start end <&8
        [[ $label == "$name" && $start =~ ^[1-9][0-9]*$ && $end =~ ^[1-9][0-9]*$ ]]
        ((start>=next && start%2048==0 && (end-start)*512==sizes[$name] && end*512<=capacity))
        next=$end
        lpunpack --slot="$n" --partition="$name" raw . >unpack.log 2>&1
        cmp "$name.img" "$slot/$p.img"
        sha256sum "$name.img" >>result/logical.sha256
        unlink "$name.img"
    done
    echo "Verified seven partition entries on slot $slot"
done
[[ $(wc -l <extents) == $((7*${#records[@]})) ]]
cmp groups expected
jq -s --arg geometry "$geometry" --argjson bytes "$capacity" --argjson tail "$((capacity-next*512))" --arg empty "$empty" '
    {schema_version:1,role:"penguin-shared-super",proof_only:true,flash_targets:[],
     storage_admission:"uke-separate-fedora-v1",geometry_sha256:$geometry,
     expanded_bytes:$bytes,tail_bytes:$tail,slots:.} |
     if $empty!="" then .schema_version=2 | .empty_slot=$empty else . end' "${records[@]}" >result/shared-super.json
bash "$here/shared-layout.sh" result/shared-super.json result/layout.txt result/logical.sha256
(cd result;sha256sum super.img layout.txt logical.sha256 shared-super.json >SHA256SUMS)
mv -Tn result "$out"
[[ ! -e result ]]
