#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Create a new, empty Uke metadata filesystem on the development PC.
# No source partition, existing filesystem, block device or flash operation.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && $EUID != 0 && $(uname -sm) == "Linux x86_64" &&
   $2 =~ ^[0-9a-f]{64}$ && $4 =~ ^[0-9a-f]{64}$ ]] || {
    echo "Usage: $0 GEOMETRY GEOMETRY_SHA256 PRELINK PRELINK_SHA256 NEW_DIRECTORY" >&2
    exit 2
}
[[ -f $1 && ! -L $1 && $(stat -c%s -- "$1") -le 65536 && -d $3 &&
   ! -e $5 && ! -L $5 && -n $5 ]]
for name in SHA256SUMS init fstab.qcom vbmeta_system.img;do
    [[ -f $3/$name && ! -L $3/$name ]]
done
parent=$(realpath -e -- "$(dirname -- "$5")")
out=$parent/$(basename -- "$5")
[[ $(df --output=avail -B1 "$parent" |tail -1) -gt 1140850688 ]]
work=$(mktemp -d -- "$parent/.uke-metadata.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
trap 'exit 1' HUP INT TERM
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
cp -- "$1" "$work/geometry.json"
cp -- "$3"/{SHA256SUMS,init,fstab.qcom,vbmeta_system.img} "$work/"
cd "$work"
[[ $(digest geometry.json) == "$2" && $(digest SHA256SUMS) == "$4" ]]
sha256sum init fstab.qcom vbmeta_system.img |cmp - SHA256SUMS
# The reviewed first stage mounts metadata without a format fallback.
[[ $(digest fstab.qcom) == cc64f4adc5796f1c5f681d69e2fc76f904c1859c8148264f7ae95fce1c642691 ]]
bytes=$(jq -ser 'select(length==1) | .[0] | select(.product=="uke" and
    .partitions.metadata==67108864 and .partitions.super==11274289152) |
    .partitions.metadata' geometry.json)
mkdir result
img=result/metadata.img
truncate -s "$bytes" "$img"
mkfs.f2fs -t 0 -b 4096 -R 0:0 "$img" >format.log
# Settle the new image's NAT bitmap and both checkpoints before the
# independent read-only pass. Never run the repair step on input files.
fsck.f2fs --no-kernel-check -f -y "$img" >initialize.log
pin=$(digest "$img")
fsck.f2fs --no-kernel-check --dry-run -N -t "$img" >inspect.log
[[ $(stat -c%s "$img") == "$bytes" && $(digest "$img") == "$pin" &&
   $(blkid -p -s TYPE -o value "$img") == f2fs ]]
cmp -n 3072 -i 1024:5120 "$img" "$img"
grep -Eq '^Info: checkpoint state = .* unmount$' inspect.log
grep -Eq '^\[FSCK\] valid_inode_count matched with CP +\[Ok\.\.\] \[0x1\]$' inspect.log
grep -Eq '^\[FSCK\] other corrupted bugs +\[Ok\.\.\]$' inspect.log
if grep -Eq '(^Info: Corrupted|^\[FSCK\].*\[Fail|^\[ASSERT)' inspect.log;then exit 1;fi
jq -n --arg geometry "$2" --arg profile "$4" --arg image "$pin" --argjson bytes "$bytes" \
    '{schema:1,product:"uke",filesystem:"f2fs",mount:"/metadata",bytes:$bytes,
      geometry_sha256:$geometry,prelink_sha256:$profile,image_sha256:$image,
      empty:true,flash_targets:[]}' >result/metadata.json
(cd result;sha256sum metadata.img metadata.json >SHA256SUMS;chmod 400 metadata.img metadata.json SHA256SUMS)
mv -nT -- result "$out"
[[ ! -d result ]]
