#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise a mirrored allocation and keep no generated disk.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 5 && $EUID != 0 ]] || {
    echo "Usage: $0 GEOMETRY LOGICAL LOGICAL_PIN V4 V4_PIN" >&2;exit 2
}
builder=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin/shared-super.sh")
geometry=$(realpath -e "$1")
logical=$(realpath -e "$2")
v4=$(realpath -e "$4")
work=$(mktemp -d "$logical/../mirror.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
slot=("$logical" "$3" "$v4" "$5")
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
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
cd mirror
sha256sum --strict --quiet -c SHA256SUMS
jq -e --arg logical "$3" --arg boot "$5" '
    .proof_only==true and .flash_targets==[] and .role=="penguin-shared-super" and
    .expanded_bytes==11274289152 and .tail_bytes>=0 and
    [.slots[].slot]==["a","b"] and all(.slots[];.logical_pin==$logical and .v4_pin==$boot)' shared-super.json >/dev/null
for slot in a b;do
    for p in system system_ext product vendor odm system_dlkm vendor_dlkm;do
        hash=$(awk -v f="$p.img" '$2==f{print $1}' "$logical/SHA256SUMS")
        [[ $hash =~ ^[a-f0-9]{64}$ ]]
        echo "$hash  ${p}_$slot.img"
    done
done |cmp - logical.sha256
[[ $(digest "$logical/SHA256SUMS") == "$3" && $(digest "$v4/SHA256SUMS") == "$5" ]]
cat SHA256SUMS
echo 'PASS mirrored PenguinOS super, both groups and all fourteen partition digests'
