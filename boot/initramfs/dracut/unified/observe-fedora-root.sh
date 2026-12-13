#!/bin/sh
# SPDX-License-Identifier: MIT
# Carry the mounted Fedora root identity into the running system.
set -eu
export LC_ALL=C
umask 077

release=$(uname -r)
cmp -s /.uke-boot-selection - <<EOF_SELECTION
schema_version=1
target_os=linux
linux_root_profile=linux
source=default
release_id=$release
EOF_SELECTION

partition=/dev/disk/by-partlabel/linux
device_id=$(stat -Lc '%t:%T' -- "$partition")
major=${device_id%:*}
minor=${device_id#*:}
case "$major:$minor" in
    :*|*:|*[!0-9a-f:]*) exit 1;;
esac
device=$(printf '%d:%d' "0x$major" "0x$minor")
[ "$device" != 0:0 ]
mounted=$(findmnt --kernel --mountpoint /sysroot --noheadings --raw --output MAJ:MIN,FSROOT,FSTYPE)
[ "$mounted" = "$device / ext4" ]

cmdline_slot=$(awk '
    { for (i=1; i<=NF; ++i) {
        if ($i !~ /^androidboot[.]slot_suffix=/) continue
        if (++slots > 1 || $i !~ /^androidboot[.]slot_suffix=_[ab]$/) exit 1
        print substr($i, length($i)-1)
    } }
' /proc/cmdline)
bootconfig_slot=
if [ -r /proc/bootconfig ]; then
    bootconfig_slot=$(awk '
        /^[[:space:]]*androidboot[.]slot_suffix[[:space:]]*=/ {
            if (++slots > 1 || $0 !~ /=[[:space:]]*"_[ab]"[[:space:]]*$/) exit 1
            sub(/^.*"_/, "_"); sub(/"[[:space:]]*$/, ""); print
        }
    ' /proc/bootconfig)
fi
[ -z "$cmdline_slot" ] || [ -z "$bootconfig_slot" ] || [ "$cmdline_slot" = "$bootconfig_slot" ]

report=$(mktemp /run/initramfs/.uke-fedora-root.XXXXXXXX)
trap 'if [ -f "$report" ]; then rm -- "$report"; fi' EXIT
cat /.uke-boot-selection > "$report"
printf 'root_filesystem=ext4\nroot_device=%s\nslot_suffix=%s\n' \
    "$device" "${cmdline_slot:-$bootconfig_slot}" >> "$report"
mv -T -- "$report" /run/initramfs/uke-fedora-root
