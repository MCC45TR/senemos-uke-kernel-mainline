#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise a mirrored allocation or recheck a retained image.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && ( $# == 5 || ( $# == 9 && ${6:-} == --verify ) ||
    ( $# == 10 && ${6:-} == --verify-single && ${10:-} =~ ^[ab]$ ) ) ]] || {
    echo "Usage: $0 GEOMETRY LOGICAL LOGICAL_PIN V4 V4_PIN [--verify SUPER SUPER_PIN CORE_PIN | --verify-single SUPER SUPER_PIN CORE_PIN a|b]" >&2;exit 2
}
self=$(realpath -e "$0")
builder=$(realpath -e "$(dirname "$self")/../../boot/android17/penguin/shared-super.sh")
geometry=$(realpath -e "$1")
logical=$(realpath -e "$2")
v4=$(realpath -e "$4")
slot=("$logical" "$3" "$v4" "$5")
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
check_image(){
    local mirror=$1 super_pin=$2 core=$3 part name hash s
    local -a populated=(a b)
    if [[ -n ${4:-} ]];then populated=("$4");fi
    local -a parts=(system system_ext product vendor odm system_dlkm vendor_dlkm)
    [[ $core =~ ^[a-f0-9]{64}$ && $super_pin =~ ^[a-f0-9]{64}$ ]]
    local -a leaves=({odm,product,system,system_dlkm,system_ext,vbmeta_system,vendor,vendor_dlkm}.img shared.json)
    local -a headers=({boot-descriptors,boot,dtbo,init_boot,vendor_boot}.img boot.json shared-v4.json inputs.sha256)
    for name in "$logical/SHA256SUMS" "${leaves[@]/#/$logical/}" "$v4/SHA256SUMS" "${headers[@]/#/$v4/}" \
        "$mirror"/{SHA256SUMS,super.img,layout.txt,logical.sha256,shared-super.json};do
        [[ -f $name && ! -L $name ]]
    done
    [[ $(digest "$mirror/SHA256SUMS") == "$super_pin" &&
       $(digest "$logical/SHA256SUMS") == "${slot[1]}" && $(digest "$v4/SHA256SUMS") == "${slot[3]}" ]]
    bash "$(dirname "$builder")/shared-layout.sh" "$mirror/shared-super.json" "$mirror/layout.txt" "$mirror/logical.sha256"
    jq -es --arg selected "${populated[*]}" --arg logical "${slot[1]}" --arg boot "${slot[3]}" --arg core "$core" \
        --arg geometry "$(digest "$geometry")" --arg image "$(digest "$v4/boot.img")" \
        --arg child "$(digest "$logical/vbmeta_system.img")" '
        length==4 and (.[0] as $s | .[1] as $l | .[2] as $v | .[3] as $m |
        $s.role=="penguin-shared-super" and $s.expanded_bytes==11274289152 and $s.tail_bytes>=0 and
        $s.storage_admission=="uke-separate-fedora-v1" and $s.storage_admission==$l.storage_admission and
        $l.role=="penguin-shared-logical" and $v.role=="penguin-shared-v4" and $v.root_signed==false and
        all($l,$v;.schema_version==1) and
        all($s,$v;.proof_only==true and .flash_targets==[] and .geometry_sha256==$geometry) and
        [$s.slots[].slot]==($selected|split(" ")) and all($s.slots[];.logical_pin==$logical and .v4_pin==$boot and
            .logical_bytes==$l.logical_bytes) and
        all($s.slots[],$l,$v;.core_sha256==$core and .release_id==$m.release_id) and
        all($s.slots[],$l;.boot_sha256==$image and .vbmeta_system_sha256==$child) and
        $m.boot.boot_sha256==$image and $m.android_bootstrap.vbmeta_system_sha256==$child and
        $m.android_bootstrap.persist_block_readonly==true and
        $m.android_bootstrap.payload_sha256==$v.embedded_payload_sha256)' \
        "$mirror/shared-super.json" "$logical/shared.json" "$v4/shared-v4.json" "$v4/boot.json" >/dev/null ||
        { echo 'Mirror does not match the selected core and boot inputs' >&2;exit 1; }
    (cd "$logical";sha256sum -- "${leaves[@]}" |cmp - SHA256SUMS)
    (cd "$v4";sha256sum -- "${headers[@]}" |cmp - SHA256SUMS
        sha256sum boot.img init_boot.img vendor_boot.img dtbo.img |cmp - inputs.sha256)
    (cd "$mirror";sha256sum super.img layout.txt logical.sha256 shared-super.json |cmp - SHA256SUMS)
    for s in "${populated[@]}";do
        for part in "${parts[@]}";do
            hash=$(awk -v f="$part.img" '$2==f{print $1}' "$logical/SHA256SUMS")
            [[ $hash =~ ^[a-f0-9]{64}$ ]]
            echo "$hash  ${part}_$s.img"
        done
    done |cmp - "$mirror/logical.sha256"
    cat "$mirror/SHA256SUMS"
    echo "PASS PenguinOS super and seven partition digests per populated slot (${populated[*]})"
}
if (( $# >= 9 ));then
    check_image "$(realpath -e "$7")" "$8" "$9" "${10:-}"
    exit 0
fi
work=$(mktemp -d "$logical/../mirror.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
refuse(){
    local expected=$1
    shift
    if bash "$builder" "$@" refused >error 2>&1;then echo 'Unexpected super output' >&2;exit 1;fi
    [[ ! -e refused && ! -L refused ]]
    grep -Fxq "$expected" error || { tail error >&2;exit 1; }
}
refuse 'Wrong input pin for slot a' "$geometry" "$logical" "$(printf '%064d' 0)" "$v4" "$5" "${slot[@]}"
mkdir changed
cp --reflink=always "$v4"/*.{img,json} "$v4/inputs.sha256" changed/
# Both file lists are self-consistent. A different kernel must not be
# paired with the module filesystems from the selected signed core.
jq '.core_sha256=("0"*64)' "$v4/shared-v4.json" >changed/shared-v4.json
(cd changed;sha256sum -- *.img *.json inputs.sha256 >SHA256SUMS)
refuse 'Shared boot and logical images disagree for slot a' "$geometry" \
    "$logical" "$3" changed "$(digest changed/SHA256SUMS)" "${slot[@]}"
cp "$v4/shared-v4.json" changed/
jq '.android_bootstrap.persist_block_readonly=false' "$v4/boot.json" >changed/boot.json
(cd changed;sha256sum -- *.img *.json inputs.sha256 >SHA256SUMS)
refuse 'Shared boot and logical images disagree for slot b' "$geometry" "${slot[@]}" \
    "$logical" "$3" changed "$(digest changed/SHA256SUMS)"
echo 'PASS wrong pin, mismatched kernel and writable persist refused'
bash "$builder" "$geometry" "${slot[@]}" "${slot[@]}" mirror
mkdir stale
cp --reflink=always mirror/* stale/
for i in 0 1;do
    jq --argjson i "$i" '.slots[$i].core_sha256=("0"*64)' mirror/shared-super.json >stale/shared-super.json
    (head -3 mirror/SHA256SUMS;cd stale;sha256sum shared-super.json) >stale/SHA256SUMS
    if bash "$self" "$geometry" "${slot[@]}" --verify stale "$(digest stale/SHA256SUMS)" \
        "$(jq -er .core_sha256 "$logical/shared.json")" >error 2>&1;then
        echo "Accepted stale slot $i" >&2;exit 1
    fi
    grep -Fxq 'Mirror does not match the selected core and boot inputs' error
done
echo 'PASS stale core refused separately on each slot'
check_image mirror "$(digest mirror/SHA256SUMS)" "$(jq -er .core_sha256 "$logical/shared.json")"
