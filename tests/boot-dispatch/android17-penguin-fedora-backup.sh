#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Validate full, unmodified A/B rollback copies before a PenguinOS trial.
# Only supports the Uke Fedora v4 deployment with root on userdata.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 6 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] || {
    echo "Usage: $0 COPY_DIR DEVICE_SUMS RPM_BOOT_A_SHA256 RPM_BOOT_B_SHA256 DTBO DTBO_SHA256" >&2
    exit 2
}
pg=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin")
for pin in "$3" "$4" "$6";do [[ $pin =~ ^[a-f0-9]{64}$ ]];done
[[ -d $1 && ! -L $1 && -O $1 && $(stat -c%a "$1") == 700 &&
   -f $2 && ! -L $2 && $(stat -c%s "$2") -le 4096 && -f $5 && ! -L $5 ]]
src=$(realpath -e -- "$1")
sums=$(realpath -e -- "$2")
dtbo=$(realpath -e -- "$5")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
(( $(df -B1 --output=avail .|tail -1)>2147483648 ))
digest(){ sha256sum <"$1" |cut -c1-64; }
# Limit the manifest to the fourteen known names. Never pass an external
# path from the receipt directly to sha256sum -c.
for slot in a b;do
    for item in boot:96 init_boot:8 vendor_boot:96 dtbo:24 recovery:100 vbmeta:0 vbmeta_system:0;do
        name=${item%:*}_$slot.img
        bytes=$(( ${item#*:} * 1048576 ))
        if ((bytes==0));then bytes=131072;fi
        [[ -f $src/$name && ! -L $src/$name && -O $src/$name &&
           $(stat -c%a "$src/$name") == 600 && $(stat -c%s "$src/$name") == "$bytes" ]]
        cp --reflink=auto "$src/$name" .
        [[ $(stat -c%s "$name") == "$bytes" ]]
        sha256sum "$name" >>actual
    done
done
sort actual |cmp - <(sort "$sums")
len=$(stat -c%s "$dtbo")
(( len>=32 && len<=25165824 ))
cp -- "$dtbo" reference
[[ $(digest reference) == "$6" && $(od -An -tx1 -N4 reference|tr -d ' ') == d7b7ab1e &&
   $(od -An -tu4 --endian=big -j4 -N4 reference) -eq $len ]]
for slot in a b;do
    boot=boot_$slot.img
    head -c8 "$boot" |cmp - <(printf 'ANDROID!')
    [[ $(od -An -tu4 -j40 -N4 "$boot") -eq 4 ]]
    printf 'senemos.root=userdata androidboot.slot_suffix=_%s' "$slot" >args
    [[ $(stat -c%s args) == 48 ]]
    dd if="$boot" bs=1 skip=44 count=1536 status=none |cmp - <(cat args;head -c1488 /dev/zero)
    pin=$3
    if [[ $slot == b ]];then pin=$4;fi
    # Compare every other byte, including the partition tail, with the
    # signed RPM payload. Keep the deployed command line for restoration.
    { head -c44 "$boot";head -c48 /dev/zero;tail -c+93 "$boot"; } |
        sha256sum |grep -Fxq "$pin  -"
    head -c8 "init_boot_$slot.img"|cmp - <(printf 'ANDROID!')
    head -c8 "vendor_boot_$slot.img"|cmp - <(printf 'VNDRBOOT')
    cmp -n "$len" reference "dtbo_$slot.img"
    for part in vbmeta vbmeta_system;do
        avbtool info_image --image "${part}_$slot.img" >info
        grep -Eq '^Algorithm: +SHA256_RSA(2048|4096)$' info
    done
    "$pg/recovery-prefix.sh" "$slot" "recovery_$slot.img" "$(digest "recovery_$slot.img")" "check-$slot"
done
echo 'PASS Fedora A/B partition copies, installed boot arguments, RPM hashes, DTBO prefix and recovery measurements'
