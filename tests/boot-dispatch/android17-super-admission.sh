#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# PC only. Read the metadata prefix of a verified Uke sparse super.
# The sparse scratch file has no partition contents and cannot boot.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && $(uname -m) == x86_64 && $# == 4 && $4 =~ ^(a|b|both)$ ]] || {
    echo "Usage: $0 FIXTURE_DISPATCHER FSTAB SPARSE_SUPER a|b|both" >&2
    exit 2
}
adapter=$(realpath -e "$1")
fstab=$(realpath -e "$2")
image=$(realpath -e "$3")
[[ -x $adapter && -f $fstab && -f $image ]]
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
# 4 KiB zero fill and 98 raw blocks hold both geometries and all six
# metadata copies. Reject another chunk layout instead of guessing offsets.
prefix=$(od -An -v -tx1 -N56 "$image" |tr -d ' \n')
[[ $prefix =~ ^3aff26ed010000001c000c000010000000002a00[0-9a-f]{8}00000000c2ca0000010000001000000000000000c1ca0000620000000c200600$ ]]
dd if="$image" of=metadata iflag=skip_bytes skip=56 bs=4096 count=98 status=none
[[ $(stat -c%s metadata) == 401408 ]]
reset_image(){
    truncate -s 11274289152 disk
    dd if=metadata of=disk bs=4096 seek=1 conv=notrunc status=none
}
probe(){
    "$adapter" --check-android-super-fixture disk "_$1" "$fstab"
}
reject(){
    local status=0
    probe "$1" >out 2>err || status=$?
    [[ $status == 1 && ! -s out ]] && grep -Fq "$2" err || { cat err >&2;exit 1; }
}
reset_image
reject c 'invalid Android super request'
for slot in a b;do
    if [[ $4 != both && $4 != "$slot" ]];then
        reject "$slot" 'missing or unusable Android logical partition:'
        continue
    fi
    probe "$slot"
    index=0;other=b
    if [[ $slot == b ]];then index=1;other=a;fi
    first=$((12288 + index * 65536))
    second=$((first + 3 * 65536))
    # A broken mirror must not be silently accepted by the selected slot.
    printf '\0' |dd of=disk bs=1 seek="$second" conv=notrunc status=none
    reject "$slot" 'inconsistent Android super metadata'
    if [[ $4 == both ]];then probe "$other";fi
    reset_image
    # Corrupt both copies identically, preserving magic and geometry.
    for offset in "$first" "$second";do
        printf '\377' |dd of=disk bs=1 seek="$((offset + 256))" conv=notrunc status=none
    done
    reject "$slot" 'metadata checksum differs'
    reset_image
    truncate -s 10737418240 disk
    reject "$slot" 'physical geometry differs'
    reset_image
done
# Valid liblp checksums alone must not admit a partial or writable set.
roles=(system system_ext product vendor odm system_dlkm vendor_dlkm)
for invalid in valid "${roles[@]}";do
    args=()
    for part in "${roles[@]}";do
        attribute="readonly"
        if [[ $part == "$invalid" ]];then attribute=none;fi
        args+=("--partition=${part}_a:$attribute:4096")
    done
    lpmake --device-size=16777216 --metadata-size=65536 --metadata-slots=3 --virtual-ab \
        --force-full-image --sparse "${args[@]}" --output=small.img >lpmake.log 2>&1
    simg2img small.img disk
    if [[ $invalid == valid ]];then
        probe a
        reject b 'missing or unusable Android logical partition:'
    else
        reject a "missing or unusable Android logical partition: ${invalid}_a"
    fi
done
echo "PASS dispatcher slot coverage and damaged LP metadata ($4)"
