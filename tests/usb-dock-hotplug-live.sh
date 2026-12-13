#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run on a fitted tablet after installing the kernel under test.
set -Eeuo pipefail
export LC_ALL=C

usage() {
    printf '%s\n' 'Usage: usb-dock-hotplug-live.sh start|snapshot EXPECTED_KERNEL' \
                  '       usb-dock-hotplug-live.sh check EXPECTED_KERNEL BOOT_ID CURSOR' >&2
    exit 64
}

[[ $# -ge 2 ]] || usage
operation=$1
expected=$2
[[ $expected =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+-unstable$ ]] || usage
[[ $(uname -m) == aarch64 && $(uname -r) == "$expected" ]]
grep -zFxq xiaomi,uke /sys/firmware/devicetree/base/compatible
grep -zFxq qcom,sm7675 /sys/firmware/devicetree/base/compatible
boot_id=$(cat /proc/sys/kernel/random/boot_id)

case "$operation" in
    start)
        [[ $# == 2 ]] || usage
        journal=$(journalctl -k -b -n 1 --show-cursor --no-pager)
        cursor=$(sed -n 's/^-- cursor: //p' <<< "$journal")
        [[ -n $cursor ]]
        printf 'boot_id=%s\ncursor=%s\n' "$boot_id" "$cursor"
        ;;
    snapshot)
        [[ $# == 2 ]] || usage
        printf 'kernel=%s\nboot_id=%s\n' "$expected" "$boot_id"
        if [[ -e /sys/class/typec/port0-partner ]]; then printf 'partner=present\n'; else printf 'partner=absent\n'; fi
        for attr in /sys/class/typec/port0/{data_role,power_role,orientation,power_operation_mode}; do
            if [[ -r $attr ]]; then printf '%s=%s\n' "${attr##*/}" "$(cat -- "$attr")"; fi
        done
        for attr in /sys/class/drm/card*-DP-*/{enabled,status}; do
            if [[ -r $attr ]]; then printf '%s=%s\n' "${attr#/sys/class/drm/}" "$(cat -- "$attr")"; fi
        done
        for node in /sys/bus/usb/devices/[0-9]*; do
            [[ -r $node/speed && -r $node/devpath && ${node##*/} == *-* ]] || continue
            printf 'usb=%s speed_mbps=%s\n' "${node##*/}" "$(cat -- "$node/speed")"
        done
        ;;
    check)
        [[ $# == 4 && $3 == "$boot_id" && $4 == s=* ]] || usage
        rows=$(journalctl -k -b --after-cursor "$4" --no-pager -o json \
            --output-fields=MESSAGE,PRIORITY | jq -rc '
            select(.MESSAGE | type == "string")
            | select(.MESSAGE | test("dwc3|xhci|ucsi|type.?c|pmic[ _-]glink|QMP|msm[ _-]dp|displayport|r8152"; "i"))
            | select(((.PRIORITY // "7") | tonumber) <= 3
              or (.MESSAGE | test("\\bEBUSY\\b|device or resource busy|\\b(?:ret(?:urn(?:ed)?)?|err(?:or)?|failed|status|result)[:= ]*-16(?:\\D|$)"; "i")))
            | {priority: .PRIORITY,
               message: (.MESSAGE | gsub("([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}"; "[address]"))}')
        if [[ -n $rows ]]; then printf '%s\n' "$rows"; exit 1; fi
        printf '%s\n' 'No dock-related errors or EBUSY entries in this boot window.'
        ;;
    *) usage ;;
esac
