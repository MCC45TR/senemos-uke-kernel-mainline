#!/vendor/bin/sh
# SPDX-License-Identifier: MIT
# Senemos only. The AVB-covered list and module signatures belong to the
# matching kernel. Never signal readiness on a partial or empty load.
set -eu
dir=/vendor_dlkm/lib/modules/uke-display
list=$dir/modules.load
[ -s "$list" ] && [ -s "$dir/modules.dep" ] || exit 1
/vendor/bin/toolbox modprobe -s -v --all="$list" || exit 1

# libmodprobe may return success after skipping entries. Confirm that
# each expected driver is live before releasing the ROM's existing wait.
live=' '
while read -r name size refs users state rest;do
    if [ "$state" = Live ];then live="$live$name ";fi
done </proc/modules
count=0
while IFS= read -r path;do
    case "$path" in kernel/*.ko) ;; *) exit 1;; esac
    name=${path##*/}
    name=${name%.ko}
    name=${name//-/_}
    case "$live" in *" $name "*) ;; *) exit 1;; esac
    count=$((count+1))
done <"$list"
[ "$count" = 22 ] || exit 1
exec /vendor/bin/toolbox setprop vendor.all.modules.ready 1
