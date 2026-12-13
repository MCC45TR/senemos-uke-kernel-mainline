#!/gbos/busybox sh
# SPDX-License-Identifier: MIT
# Use the fitted modem bank and firmware admission rules from the Fedora emergency initramfs.
set -eu
set -f
bb=/gbos/busybox
manifest=/gbos/adsp.sha256
umask 077

refuse() {
    printf '%s\n' "$1"
    exit 1
}

slot_from_arguments() {
    "$bb" awk '{for (i=1; i<=NF; i++) if ($i ~ /^androidboot\.slot_suffix=/) {
        if (++count > 1 || $i !~ /^androidboot\.slot_suffix=_[ab]$/) exit 1
        slot=substr($i, length($i))
    }} END {if (slot != "") print slot}'
}

slot_from_bootconfig() {
    "$bb" awk -F= '$1 ~ /^[[:space:]]*androidboot\.slot_suffix[[:space:]]*$/ {
        if (++count > 1 || NF != 2 || $2 !~ /^[[:space:]]*"_[ab]"[[:space:]]*$/) exit 1
        sub(/^[[:space:]]*"_/, "", $2); slot=substr($2, 1, 1)
    } END {if (slot != "") print slot}'
}

modem_device() (
    selected=
    set +f
    for metadata in /sys/class/block/*/uevent; do
        [ -r "$metadata" ] && "$bb" grep -Fxq "PARTNAME=modem_$1" "$metadata" || continue
        [ -z "$selected" ] || exit 1
        selected=${metadata%/uevent}
    done
    [ -n "$selected" ] || exit 1
    node=$("$bb" readlink -f "$selected") || exit 1
    case $node in /sys/devices/platform/soc/1d84000.ufshc/*/block/*/*) ;; *) exit 1 ;; esac
    [ -r "$node/partition" ] && [ "$("$bb" readlink -f /sys/devices/platform/soc/1d84000.ufshc/driver)" = /sys/bus/platform/drivers/ufshcd-qcom ] || exit 1
    device=/dev/${node##*/}
    [ -b "$device" ] || exit 1
    numbers=$("$bb" stat -Lc '%t %T' "$device") || exit 1
    set -- $numbers
    [ "$#" = 2 ] && [ "$((0x$1)):$((0x$2))" = "$("$bb" cat "$node/dev")" ] || exit 1
    printf '%s\n' "$device"
)

verify_bank() (
    device=$1
    destination=$2
    mountpoint=$("$bb" mktemp -d /gbos/modem.XXXXXXXX) || exit 1
    trap '"$bb" rmdir "$mountpoint"' EXIT
    "$bb" mount -t vfat -o ro,nosuid,nodev,noexec,umask=0077 "$device" "$mountpoint" || exit 1
    trap '"$bb" umount "$mountpoint"; "$bb" rmdir "$mountpoint"' EXIT
    verified=0
    while IFS=' ' read -r digest size name || [ -n "$digest" ]; do
        source=$mountpoint/image/adsp/$name
        [ -f "$source" ] && [ ! -L "$source" ] && [ "$("$bb" stat -c %s "$source")" = "$size" ] || exit 1
        if [ -n "$destination" ]; then
            "$bb" cp "$source" "$destination/$name" || exit 1
            source=$destination/$name
        fi
        actual=$("$bb" sha256sum "$source") || exit 1
        [ "${actual%% *}" = "$digest" ] || exit 1
        verified=$((verified+1))
    done < "$manifest"
    [ "$verified" = 56 ] || exit 1
    "$bb" umount "$mountpoint" || exit 1
    trap '"$bb" rmdir "$mountpoint"' EXIT
)

"$bb" tr '\000' '\n' </proc/device-tree/compatible | "$bb" grep -Fxq qcom,sm7675 || refuse unsupported-soc
cmdline=$(slot_from_arguments </proc/cmdline) || refuse ambiguous-cmdline-slot
dt_slot=
if [ -r /proc/device-tree/chosen/bootargs ]; then
    dt_slot=$("$bb" tr -d '\000' </proc/device-tree/chosen/bootargs | slot_from_arguments) || refuse ambiguous-dt-slot
fi
config_slot=
if [ -r /proc/bootconfig ]; then
    config_slot=$(slot_from_bootconfig </proc/bootconfig) || refuse ambiguous-bootconfig-slot
fi
slot=${cmdline:-${dt_slot:-$config_slot}}
[ -z "$dt_slot" ] || [ "$dt_slot" = "$slot" ] || refuse conflicting-slot
[ -z "$config_slot" ] || [ "$config_slot" = "$slot" ] || refuse conflicting-slot

attempt=0
while ! device=$(modem_device "${slot:-a}"); do
    attempt=$((attempt+1))
    [ "$attempt" -lt 12 ] || refuse modem-bank-unavailable
    "$bb" sleep 1
done
if [ -z "$slot" ]; then
    other=$(modem_device b) || refuse second-modem-bank-unavailable
    [ "$device" != "$other" ] && verify_bank "$other" '' || refuse second-modem-bank-firmware-mismatch
fi

[ ! -e /lib/firmware ] && [ ! -L /lib/firmware ] || refuse firmware-path-occupied
"$bb" mkdir -p /lib
staged=$("$bb" mktemp -d /lib/.adsp.XXXXXXXX)
trap '"$bb" rm -rf "$staged"' EXIT
verify_bank "$device" "$staged" || refuse modem-bank-firmware-mismatch
"$bb" chmod 755 "$staged"
"$bb" mv "$staged" /lib/firmware
trap - EXIT
