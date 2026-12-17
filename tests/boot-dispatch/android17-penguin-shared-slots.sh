#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only allocation rehearsal for two verified shared PenguinOS builds.
# No device, installer, OTA snapshot or output image.
set -Eeuo pipefail
umask 077
export LC_ALL=C
if [[ $# != 9 || $EUID == 0 ]];then
    echo "Usage: $0 GEOMETRY A_LOGICAL A_SUMS_SHA A_BOOT_JSON A_BOOT_SHA B_LOGICAL B_SUMS_SHA B_BOOT_JSON B_BOOT_SHA" >&2
    exit 2
fi
super=11274289152
limit=8317304832
jq -es --argjson capacity "$super" 'length==1 and .[0].product=="uke" and
    (.[0].partitions | .super==$capacity and .vbmeta_system_a==131072 and .vbmeta_system_b==131072
     and .boot_a==100663296 and .boot_b==100663296)' "$1" >/dev/null
parts=(system system_ext product vendor odm system_dlkm vendor_dlkm)
base=$(realpath -e "$2/..")
work=$(mktemp -d "$base/slots.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
(( $(df -B1 --output=avail "$work"|tail -1)>32*1024*1024*1024 ))
hash(){ sha256sum <"$1"|cut -d' ' -f1; }
declare -A sizes
stage(){
    local slot=$1 src=$2 pin=$3 manifest=$4 bootpin=$5 file bytes total=0
    [[ $pin =~ ^[a-f0-9]{64}$ && $bootpin =~ ^[a-f0-9]{64}$ &&
       -f $manifest && ! -L $manifest && $(stat -c%s "$manifest") -le 65536 ]]
    mkdir "$work/$slot"
    for file in SHA256SUMS shared.json vbmeta_system.img "${parts[@]/%/.img}";do
        [[ -f $src/$file && ! -L $src/$file ]]
        cp --reflink=always "$src/$file" "$work/$slot/$file"
    done
    cp --reflink=auto "$manifest" "$work/$slot/boot.json"
    pushd "$work/$slot" >/dev/null
    [[ $(hash SHA256SUMS) == "$pin" && $(hash boot.json) == "$bootpin" ]]
    # Generate the exact expected file list instead of following arbitrary paths.
    for file in "${parts[@]}";do
        bytes=$(stat -c%s "$file.img")
        ((bytes>0 && bytes%4096==0 && bytes<=limit))
        total=$((total+bytes))
        sizes[${file}_$slot]=$bytes
    done
    ((total<=limit))
    [[ $(stat -c%s vbmeta_system.img) -le 8192 ]]
    jq -es --slurpfile b boot.json --argjson total "$total" --arg child "$(hash vbmeta_system.img)" '
        length==1 and ($b|length)==1 and (.[0] as $r | $b[0] as $m |
        $r.schema_version==1 and $r.role=="penguin-shared-logical" and
        $m.boot_profile=="systemd-shared-v1" and $m.boot.boot_bytes==100663296 and
        $m.boot.external_ramdisk_bytes==0 and $m.android_bootstrap.profile_id=="penguin-uke-senemos" and
        $m.android_bootstrap.device=="uke" and $m.android_bootstrap.android_api==37 and
        $r.storage_admission=="uke-separate-fedora-v1" and
        $r.storage_admission==$m.android_bootstrap.storage_admission and
        $r.release_id==$m.release_id and $r.release_id==$m.android_bootstrap.release_id and
        $r.logical_bytes==$total and $r.vbmeta_system_sha256==$child and
        $child==$m.android_bootstrap.vbmeta_system_sha256 and
        $r.input_sha256==$m.android_bootstrap.input_manifest_sha256 and
        $r.boot_sha256==$m.boot.boot_sha256 and
        all($r.boot_sha256,$r.input_sha256,$r.core_sha256,$r.vendor_receipt_sha256;test("^[a-f0-9]{64}$")))' shared.json >/dev/null
    sha256sum *.img shared.json |cmp - SHA256SUMS
    echo "Slot $slot verified shared inputs, $total logical bytes"
    popd >/dev/null
}
stage a "$2" "$3" "$4" "$5"
stage b "$6" "$7" "$8" "$9"
cd "$work"
# Compare a single-slot base with a fully allocated second group. Do not use
# this synthetic placement for an existing tablet or assume free COW space.
geometry(){
    local name=$1 slot p bytes
    local -a args=()
    for slot in a b;do
        args+=(-g "xiaomi_dynamic_partitions_$slot:$limit")
        for p in "${parts[@]}";do
            bytes=${sizes[${p}_$slot]}
            if [[ $name == first && $slot == b ]];then bytes=0;fi
            args+=(-p "${p}_$slot:readonly:$bytes:xiaomi_dynamic_partitions_$slot")
        done
    done
    lpmake -F -S --virtual-ab -d "$super" -m 65536 -s 3 "${args[@]}" -o "$name.sparse" >"$name.log"
    simg2img "$name.sparse" "$name.raw"
    [[ $(stat -c%s "$name.raw") == "$super" ]]
    lpdump --slot=0 "$name.raw" >"$name.map"
    grep -Fxq '  First sector: 2048' "$name.map"
    grep -Fxq 'Header flags: virtual_ab_device' "$name.map"
    grep -Fxq 'Metadata slot count: 3' "$name.map"
    [[ $(grep -Fxc "  Maximum size: $limit bytes" "$name.map") == 2 ]]
    awk '/^  Name: /{p=$2}
         /^  Group: /{g=$2}
         /^  Attributes: /{print p,g,$2}' "$name.map" >"$name.groups"
    for slot in a b;do
        for p in "${parts[@]}";do
            echo "${p}_$slot xiaomi_dynamic_partitions_$slot readonly"
        done
    done |cmp - "$name.groups"
    awk '/^super: / {sub(/:$/,"",$4);print $5,$2,$4}' "$name.map" >"$name.extents"
}
geometry first
geometry both
[[ $(wc -l <first.extents) == 7 && $(wc -l <both.extents) == 14 ]]
head -7 both.extents |cmp - first.extents
next=2048
index=0
while read -r name start end;do
    [[ $start =~ ^[1-9][0-9]*$ && $end =~ ^[1-9][0-9]*$ ]]
    slot=a
    if ((index>=7));then slot=b;fi
    p=${parts[index%7]}
    [[ $name == "${p}_$slot" ]]
    bytes=${sizes[$name]}
    ((start>=next && start%2048==0 && (end-start)*512==bytes && end*512<=super))
    if ((index==7));then
        # Change only the synthetic metadata region. Keep the original A data.
        cp --reflink=always first.raw trial.raw
        dd if=both.raw of=trial.raw bs=1M count=1 conv=notrunc status=none
    fi
    disk=first.raw
    if [[ $slot == b ]];then disk=trial.raw;fi
    xfs_io -c "reflink $slot/$p.img 0 $((start*512)) $bytes" "$disk" >/dev/null
    cmp -n "$bytes" -i "0:$((start*512))" "$slot/$p.img" "$disk"
    next=$end
    index=$((index+1))
done <both.extents
# Every metadata slot must still represent the exact expected table.
for n in 0 1 2;do
    lpdump --slot="$n" trial.raw |tail -n+2|cmp - <(tail -n+2 both.map)
done
for slot in a b;do
    n=0
    if [[ $slot == b ]];then n=1;fi
    for p in "${parts[@]}";do
        out=${p}_$slot.img
        lpunpack --slot="$n" --partition="${p}_$slot" trial.raw . >unpack.log 2>&1
        cmp "$out" "$slot/$p.img"
        unlink "$out"
    done
    echo "PASS slot $slot, seven identical liblp readbacks"
done
echo "PASS A extents unchanged, three metadata tables, $((super-next*512)) bytes after last extent"
