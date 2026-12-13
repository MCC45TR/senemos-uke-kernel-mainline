#!/gbos/busybox sh
# SPDX-License-Identifier: MIT

bb=/gbos/busybox
[ "$$" = 1 ] || exit 64
export PATH=/gbos
umask 077

finish() {
    [ -z "${gadget:-}" ] || printf '\n' > "$gadget/UDC"
    "$bb" reboot -f
    while :; do "$bb" sleep 30; done
}
trap finish EXIT
"$bb" mount -t proc -o nosuid,nodev,noexec proc /proc || exit 1
"$bb" mount -t sysfs -o nosuid,nodev,noexec sysfs /sys || exit 1
"$bb" mount -t devtmpfs -o nosuid,noexec devtmpfs /dev || exit 1

report() {
    printf 'UKE_GBOS_RAM %s\n' "$*" >> /gbos/report
    printf '<5>UKE_GBOS_RAM %s\n' "$*" > /dev/kmsg 2>/dev/null || :
    printf 'UKE_GBOS_RAM %s\n' "$*" > /dev/console 2>/dev/null || :
    if [ -c /dev/pmsg0 ]; then
        printf 'UKE_GBOS_RAM %s\n' "$*" > /dev/pmsg0 2>/dev/null || :
    fi
}
screen_report() {
    [ -r /sys/class/graphics/fb0/name ] && [ -c /dev/tty0 ] || return 0
    printf '\nUKE_GBOS_RAM %s\n' "$*" > /dev/tty0 2>/dev/null || :
}
release=$("$bb" uname -r)
report "stage=pid1 release=$release"
screen_report "stage=pid1 release=$release"
report "online=$("$bb" cat /sys/devices/system/cpu/online)"
read_bootargs() {
    "$bb" awk -v source="$1" '
        { for (i = 1; i <= NF; i++) if ($i ~ /^androidboot\.(slot_suffix|verifiedbootstate|vbmeta\.(device_state|size|digest))=/)
            print source " " $i }
    '
}
{
    read_bootargs cmdline < /proc/cmdline
    if [ -r /proc/device-tree/chosen/bootargs ]; then
        "$bb" tr '\000' '\n' < /proc/device-tree/chosen/bootargs | read_bootargs abl
    fi
    if [ -r /proc/bootconfig ]; then
        "$bb" awk '/^androidboot\.(slot_suffix|verifiedbootstate|vbmeta\.(device_state|size|digest)) = / {
            print "bootconfig " $0
        }' /proc/bootconfig
    fi
} | while IFS= read -r property; do report "$property"; done
if ! "$bb" tr '\000' '\n' < /proc/device-tree/compatible | "$bb" grep -Fxq xiaomi,uke; then
    report 'stage=other-board usb=disabled'
    exit 0
fi
report 'board=xiaomi,uke'
usb_profile=$({ "$bb" tr -d '\000' < /proc/device-tree/chosen/senemos,usb-profile; } 2>/dev/null) || usb_profile=
case $usb_profile in
    typec-v1) controller=qcom,sm7675-dwc3-typec; expected_mode=otg ;;
    '') controller=qcom,sm7675-dwc3; expected_mode=peripheral ;;
    *) report 'stage=handoff usb=unknown-profile'; exit 0 ;;
esac
report "usb_mode=$expected_mode"

ready() {
    set -- /sys/class/udc/*
    [ "$#" = 1 ] && [ -e "$1" ] || return 1
    udc=${1##*/}
    provider=$("$bb" readlink -f "$1") || return 1
    while [ "$provider" != /sys/devices ] && [ "$provider" != / ]; do
        if [ -r "$provider/of_node/compatible" ] &&
            "$bb" tr '\000' '\n' < "$provider/of_node/compatible" | "$bb" grep -Fxq "$controller"; then
            break
        fi
        provider=${provider%/*}
    done
    [ "$provider" != /sys/devices ] && [ "$provider" != / ] || return 1
    [ "$("$bb" tr -d '\000' < "$provider/of_node/dr_mode")" = "$expected_mode" ] || return 1
    [ "$expected_mode" = otg ] || return 0
    matches=0
    for role in /sys/class/usb_role/*; do
        [ -e "$role" ] || continue
        case $("$bb" readlink -f "$role") in "$provider"/*|"$provider":*) ;; *) continue ;; esac
        [ "$("$bb" cat "$role/role")" = device ] || return 1
        matches=$((matches + 1))
    done
    [ "$matches" = 1 ] || return 1
    set -- /sys/class/typec/port[0-9]
    [ "$#" = 1 ] && [ -d "$1-partner" ] || return 1
    case $("$bb" cat "$1/data_role") in device|*'[device]'*) return 0 ;; esac
    return 1
}

adsp_firmware=unavailable
while IFS= read -r module; do
    [ -n "$module" ] || continue
    if [ "$module" = qcom_q6v5_pas.ko ]; then
        report 'stage=adsp firmware=checking'
        if ! failure=$("$bb" sh /gbos/stage-adsp); then
            adsp_firmware=refused
            report "stage=adsp firmware=refused reason=${failure:-staging-error}"
            continue
        fi
        adsp_firmware=verified
        report 'stage=adsp firmware=verified'
    fi
    "$bb" insmod "/gbos/modules/$module" || report "module_load_status=failed name=$module"
done < /gbos/modules/modules.load

attempts=0
until ready; do
    attempts=$((attempts + 1))
    if [ "$attempts" = 25 ]; then
        for remote in /sys/class/remoteproc/remoteproc*; do
            if [ -r "$remote/name" ] && [ "$("$bb" cat "$remote/name")" = adsp ]; then
                report "stage=adsp state=$("$bb" cat "$remote/state")"
            fi
        done
        report 'stage=handoff usb=role-unavailable'
        screen_report 'stage=handoff usb=role-unavailable'
        "$bb" sleep 10
        exit 0
    fi
    "$bb" sleep 1
done

"$bb" mount -t configfs -o nosuid,nodev,noexec configfs /sys/kernel/config || exit 1
gadget=/sys/kernel/config/usb_gadget/gbos_ram_probe
"$bb" mkdir "$gadget" && cd "$gadget" || exit 1
printf '0x1d6b\n' > idVendor && printf '0x0104\n' > idProduct || exit 1
"$bb" mkdir strings/0x409 configs/c.1 functions/acm.gs0 || exit 1
printf 'Senemos\n' > strings/0x409/manufacturer && printf 'Uke GBOS RAM probe\n' > strings/0x409/product || exit 1
if "$bb" mkdir configs/c.1/strings/0x409; then
    printf 'GBOS-PID1 xiaomi,uke %s %s %s\n' "$release" "$expected_mode" "$adsp_firmware" > configs/c.1/strings/0x409/configuration ||
        report 'stage=handoff usb=configuration-string-unavailable'
fi
printf '500\n' > configs/c.1/MaxPower || exit 1
"$bb" ln -s "$gadget/functions/acm.gs0" configs/c.1/acm.gs0 || exit 1
ready && printf '%s\n' "$udc" > UDC || exit 1
report 'stage=handoff usb=acm'
screen_report 'stage=handoff usb=acm'
for attempt in $("$bb" seq 1 10); do
    if [ -c /dev/ttyGS0 ]; then
        "$bb" timeout -s KILL 2 "$bb" sh -c '/gbos/busybox cat /gbos/report > /dev/ttyGS0' || :
    fi
    "$bb" sleep 1
done
