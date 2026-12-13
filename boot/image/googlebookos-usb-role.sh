# SPDX-License-Identifier: MIT
# Match the fitted Uke UDC and its admitted Type-C role.
gbos_usb_select_role() {
    if ! "$bb" tr '\000' '\n' < /proc/device-tree/compatible | "$bb" grep -Fxq xiaomi,uke; then
        return 1
    fi
    usb_profile=$({ "$bb" tr -d '\000' < /proc/device-tree/chosen/senemos,usb-profile; } 2>/dev/null) || usb_profile=
    case $usb_profile in
        typec-v1) controller=qcom,sm7675-dwc3-typec; expected_mode=otg ;;
        '') controller=qcom,sm7675-dwc3; expected_mode=peripheral ;;
        *) return 1 ;;
    esac
}
gbos_usb_role_ready() {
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
