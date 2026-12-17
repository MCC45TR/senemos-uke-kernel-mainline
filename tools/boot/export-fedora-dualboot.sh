#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Convert a verified, private Fedora migration copy to a complete sparse
# Linux partition image. Never modify a release ZIP or contact a device.
set -Eeuo pipefail
umask 077
export LC_ALL=C
die(){ echo "$*" >&2;exit 1; }
[[ $# == 5 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] ||
    die "Usage: $0 ANDROID_SPARSE COPY_DIR COPY_JSON_SHA256 PLAN_SHA256 NEW_DIRECTORY"
[[ -x $1 && -f $1 && $3 =~ ^[a-f0-9]{64}$ && $4 =~ ^[a-f0-9]{64}$ &&
   ! -L $2 && -d $2 && -O $2 && ! -e $5 && ! -L $5 ]] || die 'Invalid paths or pins'
codec=$(realpath -e "$1")
src=$(realpath -e "$2")
out=$(realpath -e "$(dirname "$5")")/$(basename "$5")
[[ $out != "$src/"* && $(stat -c%a "$src") == 700 ]] || die 'Use separate private directories'
for member in copy.json linux.ext4;do
    [[ -f $src/$member && ! -L $src/$member && -O $src/$member &&
       $(stat -c%h "$src/$member") == 1 ]] || die 'Expected a private regular input'
done
(( $(stat -c%s "$src/copy.json")<=65536 )) || die 'Unexpected copy receipt size'
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
cp "$src/copy.json" .
[[ $(digest copy.json) == "$3" ]] || die 'Unexpected copy receipt'
bytes=$(jq -ser --arg plan "$4" '
    def size: type=="number" and floor==. and .%1048576==0;
    select(length==1) | .[0] |
    select(.schema_version==1 and .scope=="offline-fedora-copy" and .partition=="linux" and
           .plan_sha256==$plan and (.linux_partition_bytes | size and .>=42949672960 and .<=549755813888) and
           (.image_bytes | size and .>=134217728 and .<=68719476736) and .image_bytes<=.linux_partition_bytes and
           all(.image_sha256,.backup_sha256;type=="string" and test("^[a-f0-9]{64}$"))) |
    .image_bytes' copy.json) || die 'Copy and reviewed setup plan disagree'
# One explicit RAW chunk per 4 KiB block is the worst case. Keep the
# additional 8 GiB reserve and use a read-only snapshot of the input.
(( $(df -B1 --output=avail . |tail -1) > bytes+bytes*12/4096+28+8589934592 )) ||
    die 'Insufficient free space for a complete sparse image'
cp --reflink=always "$src/linux.ext4" raw
chmod 0400 raw
[[ $(stat -c%s raw) == "$bytes" && $(digest raw) == "$(jq -r .image_sha256 copy.json)" ]] ||
    die 'Fedora copy digest or length mismatch'
[[ $(blkid -p -s TYPE -o value raw) == ext4 && $(blkid -p -s LABEL -o value raw) == UKE_LINUX ]] ||
    die 'Unexpected root filesystem'
e2fsck -fn raw >filesystem.log
uuid=$(blkid -p -s UUID -o value raw)
[[ $uuid =~ ^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$ && $uuid != 00000000-0000-0000-0000-000000000000 ]]
dumpe2fs -h raw >header 2>dump.log
awk -v bytes="$bytes" '
    /^Block count:/ {blocks=$3}
    /^Block size:/ {size=$3}
    /^Filesystem state:/ {clean=($3=="clean")}
    END {exit !(clean && size==4096 && blocks*size==bytes)}
' header || die 'Unexpected filesystem length or state'
# Recheck the restored filesystem without mounting it or running its code.
debugfs -R 'cat /etc/fstab' raw 2>mounts.log | awk -v uuid="$uuid" '
    !NF || /^[ \t]*#/ {next}
    $0=="UUID=" uuid " / ext4 defaults,noatime,x-systemd.growfs 0 0" {root++;next}
    $0=="PARTLABEL=persist /mnt/vendor/persist ext4 ro,noload,nodev,nosuid,noexec,context=system_u:object_r:var_lib_t:s0,nofail,x-systemd.device-timeout=10s 0 0" {protected++;next}
    {bad=1}
    END {exit bad || root!=1 || protected!=1}
' || die 'Unexpected restored mount policy'
for unit in uke-install-profile uke-root-grow uke-userdata-update uke-userdata-accept;do
    debugfs -R "stat /etc/systemd/system/$unit.service" raw >unit.stat 2>unit.log
    grep -Fxq 'Fast link dest: "/dev/null"' unit.stat || die "Missing mask for $unit"
done
debugfs -R 'cat /var/lib/senemos/installation/profile' raw 2>profile.log |cmp - <(printf 'format=1\nroot=linux\n')
mkdir result
"$codec" encode raw result/linux.img
"$codec" compare result/linux.img raw
jq --arg receipt "$3" --arg sha "$(digest result/linux.img)" --argjson bytes "$(stat -c%s result/linux.img)" '
    {schema_version:1,scope:"offline-fedora-sparse",partition:"linux",flash_targets:[],
     plan_sha256,copy_receipt_sha256:$receipt,linux_partition_bytes,
     raw_sha256:.image_sha256,expanded_bytes:.image_bytes,stored_bytes:$bytes,sha256:$sha}' \
    copy.json >result/linux.json
(cd result;sha256sum linux.img linux.json >SHA256SUMS)
mv -nT result "$out"
[[ ! -e result ]]
echo 'Verified private Fedora linux.img. No device or installer changes.'
