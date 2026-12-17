#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Rehearse migration on a new, independent copy of an offline backup.
set -Eeuo pipefail
export LC_ALL=C
umask 077
die() { echo "$*" >&2; exit 1; }
[[ ( $# == 6 || ( $# == 7 && $7 == --reflink ) ) && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] ||
    die "Usage: $0 BACKUP SHA256 PLAN PLAN_SHA256 COMPACT_MIB NEW_DIRECTORY [--reflink] (unprivileged PC)"
[[ -f $1 && ! -L $1 && -O $1 && -f $3 && ! -L $3 && ! -e $6 && ! -L $6 &&
   $2 =~ ^[0-9a-f]{64}$ && $4 =~ ^[0-9a-f]{64}$ && $5 =~ ^[1-9][0-9]{2,5}$ ]] ||
    die 'Expected a private regular backup, two pins, a size and an unused destination'
backup=$(realpath -e -- "$1")
plan=$(realpath -e -- "$3")
out=$(realpath -e -- "$(dirname -- "$6")")/$(basename -- "$6")
mib=1048576
(( $5 >= 128 && $5 <= 65536 )) || die 'Unsupported compact image size'
target=$(($5*mib))
exec 8< "$backup"
src=/proc/self/fd/8
flock -sn 8 || die 'Backup in use'
identity() { stat -Lc '%d %i %s %y %z' "$src"; }
before=$(identity)
[[ -f $src && -O $src && $(stat -Lc %s "$src") -le 549755813888 && $(stat -c %s "$plan") -le 1048576 ]]
work=$(mktemp -d -- "$out.work.XXXXXXXX")
cd "$work"
mkdir mount result
cleanup() {
    if mountpoint -q mount; then fusermount3 -u mount || return 1; fi
    if [[ -n ${server:-} ]]; then
        kill -TERM "$server" 2>/dev/null || :
        wait "$server" || :
    fi
    # Never recurse into a FUSE mount, including on an interrupted edit.
    rmdir mount || return 1
    cd /
    find "$work" -depth -delete
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
digest() { sha256sum < "$1" | cut -d' ' -f1; }
cp -- "$plan" plan
[[ $(digest plan) == "$4" ]] || die 'Unexpected split plan'
# This is a size check, never authority to commit a GPT or install an image.
capacity=$(jq -ser '
    select(length==1) | .[0] |
    select(.format=="ure-multiboot-plan" and .request.action=="setup" and
           .request.userdata_filesystem=="f2fs") | .new_rows |
    select(type=="array" and (map(.label)|unique|length)==length and
        all(.[]; .label==.role and (.role|IN("userdata","uke_boot_state","fedora_rescue","esp","linux_boot","linux","linux_swap")) and
            (.bytes | type=="number" and floor==. and .>0 and .%1048576==0)) and
        (map(.bytes)|add)<=549755813888 and
        any(.[]; .label=="userdata" and .bytes>=68719476736) and
        any(.[]; .label=="uke_boot_state" and .bytes==4194304)) |
    .[] | select(.label=="linux" and .bytes>=42949672960) | .bytes' plan) || die 'Unexpected split layout'
(( target <= capacity )) || die 'Compact copy exceeds the linux partition'
[[ $(digest "$src") == "$2" ]] || die 'Unexpected backup digest'
[[ $(blkid -p -s TYPE -o value "$src") == ext4 &&
   $(blkid -p -s LABEL -o value "$src") == UKE_LINUX ]] || die 'Expected Fedora UKE_LINUX ext4'
uuid=$(blkid -p -s UUID -o value "$src")
[[ $uuid =~ ^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$ && $uuid != 00000000-0000-0000-0000-000000000000 ]]
dumpe2fs -h "$src" > header
field() { awk -F: -v key="$1" '$1==key {gsub(/ /,"",$2);print $2}' header; }
blocks=$(field 'Block count')
unused=$(field 'Free blocks')
[[ $(field 'Filesystem state') == clean && $(field 'Block size') == 4096 &&
   $blocks =~ ^[0-9]{1,9}$ && $unused =~ ^[0-9]{1,9}$ ]] || die 'Expected clean 4K ext4'
used=$(((blocks-unused)*4096))
(( blocks*4096 == $(stat -Lc %s "$src") && target < blocks*4096 &&
   used > 0 && used < target )) || die 'Incompatible backup or insufficient target capacity'
check_space() {
    local available
    available=$(df -B1 --output=avail . | tail -1)
    (( available > $1 + target + 8589934592 )) || die 'Insufficient workspace and recovery reserve'
}
clone_bytes=$used
if [[ ${7:-} == --reflink ]]; then clone_bytes=0; fi
check_space "$clone_bytes"
e2fsck -fn "$src" > source-check
image=result/linux.ext4
if [[ ${7:-} == --reflink ]]; then
    # Only share extents when the independent backup is already identical
    # to an allocated-block image. Never propagate stale free-space data.
    cp --reflink=always -- "$src" "$image"
    e2image -ra "$src" - | cmp - "$image" > clone-compare ||
        die 'Reflink requires an exact e2image -ra backup'
else
    e2image -ra "$src" "$image"
fi
[[ $(identity) == "$before" ]] || die 'Backup changed during copy'
chmod 0600 "$image"
e2fsck -fn "$image" > clone-check
check_space 0

profile=/var/lib/senemos/installation/profile
units=/etc/systemd/system
check_inode() {
    local path=$1 type=$2 mode=$3
    debugfs -R "stat $path" "$image" > stat 2> debug
    if ! grep -Eq "^Inode: +[0-9]+ +Type: $type +Mode: +$mode " stat ||
        ! grep -Eq '^User: +0 +Group: +0 ' stat ||
        ! grep -Eq '^Links: 1 ' stat; then
        die "Unexpected inode for $path"
    fi
    debugfs -R "ea_get -f context $path security.selinux" "$image" >/dev/null 2> debug
    [[ -s context ]] || die "Missing SELinux label for $path"
}
save_labels() {
    check_inode /etc/fstab regular 0644
    mv context "$1.fstab"
    check_inode "$profile" regular 0600
    mv context "$1.profile"
    check_inode "$units/uke-install-profile.service" symlink 0777
    grep -Fxq 'Fast link dest: "/dev/null"' stat
    mv context "$1.unit"
}
save_labels original
label_matches() {
    printf '%s' "$2" > expected-label
    if ! cmp -s expected-label "$1"; then printf '\0' >> expected-label; fi
    cmp -s expected-label "$1" || die "Unexpected SELinux label on $1"
}
label_matches original.fstab system_u:object_r:etc_t:s0
label_matches original.unit system_u:object_r:systemd_unit_file_t:s0
printf 'format=1\nroot=userdata\n' > old-profile
printf 'format=1\nroot=linux\n' > new-profile
printf '%s\n' 'PARTLABEL=persist /mnt/vendor/persist ext4 ro,noload,nodev,nosuid,noexec,context=system_u:object_r:var_lib_t:s0,nofail,x-systemd.device-timeout=10s 0 0' > persist
fuse2fs -f -o fakeroot,nosuid,nodev,noexec "$image" mount > fuse-log 2>&1 &
server=$!
for ((i=0;i<100;i++)); do
    if mountpoint -q mount; then break; fi
    kill -0 "$server" || die 'Cannot mount private copy'
    sleep 0.05
done
mountpoint -q mount || die 'Private FUSE mount unavailable'
for path in /etc/fstab "$profile" "$units"; do
    [[ $(realpath -e "mount$path") == "$PWD/mount$path" ]] || die "Unexpected alias at $path"
done
cmp old-profile "mount$profile"
[[ $(readlink "mount$units/uke-root-grow.service") == /dev/null ]]
[[ $(stat -c %s mount/etc/fstab) -le 65536 ]]
awk -v uuid="$uuid" '
    NR==FNR {persist=$0;next}
    !NF || /^[ \t]*#/ {print;next}
    $0==persist {protected++;print;next}
    $0=="PARTLABEL=userdata / ext4 defaults,noatime,x-systemd.growfs 0 0" {
        roots++; sub(/^PARTLABEL=userdata/,"UUID=" uuid);print;next
    }
    {bad=1}
    END {exit bad || roots!=1 || protected!=1}
' persist mount/etc/fstab > new-fstab || die 'Unexpected Fedora mount policy'
for unit in uke-userdata-update.service uke-userdata-accept.service; do
    path=mount$units/$unit
    [[ ! -e $path && ! -L $path ]] || die "Existing unit override at $unit"
done
cat new-fstab > mount/etc/fstab
cat new-profile > "mount$profile"
sync -f mount
fusermount3 -u mount
wait "$server"
unset server

# Match Uke Control's Linux profile without running any code from the image.
for unit in uke-userdata-update.service uke-userdata-accept.service; do
    printf 'symlink %s /dev/null\nea_set -f original.unit %s security.selinux\n' "$units/$unit" "$units/$unit"
done > edits
debugfs -w -f edits "$image" > edits-log 2>&1
e2fsck -pf "$image" > before-resize
check_space 0
resize2fs "$image" "${5}M"
e2fsck -fn "$image" > final-check
[[ $(stat -c %s "$image") == "$target" && $(blkid -p -s UUID -o value "$image") == "$uuid" &&
   $(blkid -p -s LABEL -o value "$image") == UKE_LINUX ]]
save_labels final
for key in profile fstab unit; do cmp "original.$key" "final.$key"; done
for unit in uke-userdata-update.service uke-userdata-accept.service; do
    check_inode "$units/$unit" symlink 0777
    grep -Fxq 'Fast link dest: "/dev/null"' stat
    cmp original.unit context
    rm context
done
debugfs -R 'cat /etc/fstab' "$image" 2> debug | cmp new-fstab -
debugfs -R "cat $profile" "$image" 2> debug | cmp new-profile -
[[ $(identity) == "$before" ]] || die 'Backup changed during preparation'
jq -n --arg src "$2" --arg plan "$4" --arg hash "$(digest "$image")" \
    --argjson capacity "$capacity" --argjson bytes "$target" \
    '{schema_version:1,scope:"offline-fedora-copy",partition:"linux",backup_sha256:$src,
      plan_sha256:$plan,linux_partition_bytes:$capacity,image_bytes:$bytes,image_sha256:$hash}' > result/copy.json
mv -nT result "$out"
[[ ! -e result ]]
echo 'Prepared offline Fedora copy. No partition or boot change.'
