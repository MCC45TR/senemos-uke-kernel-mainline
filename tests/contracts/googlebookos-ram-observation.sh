#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
summarize=$root/boot/image/summarize-googlebookos-ram-fastboot.sh
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
printf -v digest '%064d' 1

printf '%s\n' '2026-11-29T02:08:00+03:00 18d1:d00d Android' \
    '2026-11-29T02:09:00+03:00 1d6b:0104 Uke USB debug' > "$work/usb-states.log"
if bash "$summarize" b 0 "$digest" "$work" > "$work/result.json"; then exit 1; fi
jq -e '.fastboot_acknowledged and .fedora_usb_seen and (.ram_probe_usb_seen | not) and (.fedora_usb_after_probe | not)' "$work/result.json" >/dev/null

printf '%s\n' '2026-11-29T02:08:00+03:00 18d1:d00d Android' \
    '2026-11-29T02:09:00+03:00 1d6b:0104 Uke USB debug' \
    '2026-11-29T02:10:00+03:00 1d6b:0104 Uke GBOS RAM probe' > "$work/usb-states.log"
if bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"; then exit 1; fi
jq -e '.ram_probe_usb_seen and .fedora_usb_seen and (.fedora_usb_after_probe | not)' "$work/result.json" >/dev/null

printf '%s\n' '2026-11-29T02:08:00+03:00 18d1:d00d Android' \
    '2026-11-29T02:08:04+03:00 : ' \
    '2026-11-29T02:08:34+03:00 1d6b:0104 Uke GBOS RAM probe' \
    '2026-11-29T02:09:10+03:00 1d6b:0104 Uke USB debug' > "$work/usb-states.log"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '(.fastboot_acknowledged | not) and (.pid1_report_captured | not) and .ram_probe_usb_seen and .fedora_usb_after_probe' "$work/result.json" >/dev/null

printf '%s\n' 'GBOS-PID1 xiaomi,uke 7.3.6-googlebookos otg' > "$work/probe-configuration.txt"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '.usb_configuration == {kernel_release:"7.3.6-googlebookos",usb_mode:"otg"} and (.pid1_report_captured | not)' "$work/result.json" >/dev/null

printf '%s\n' 'GBOS-PID1 xiaomi,uke 7.3.6-googlebookos peripheral refused' > "$work/probe-configuration.txt"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '.usb_configuration == {kernel_release:"7.3.6-googlebookos",usb_mode:"peripheral",adsp_firmware:"refused"}' "$work/result.json" >/dev/null

printf '%s\n' 'GBOS-PID1 xiaomi,uke 7.3.6-googlebookos otg forced' > "$work/probe-configuration.txt"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '.usb_configuration == null' "$work/result.json" >/dev/null

printf '%s\n' 'GBOS-PID1 xiaomi,other 7.3.6-googlebookos otg' > "$work/probe-configuration.txt"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '.usb_configuration == null' "$work/result.json" >/dev/null

printf '%s\n' 'UKE_GBOS_RAM stage=pid1 release=7.3.6-googlebookos-probe' \
    'UKE_GBOS_RAM board=xiaomi,uke' > "$work/acm-markers.txt"
bash "$summarize" b 1 "$digest" "$work" > "$work/result.json"
jq -e '.pid1_report_captured and .fedora_usb_after_probe' "$work/result.json" >/dev/null
printf 'Passed GooglebookOS RAM USB observation, configuration string and missing acknowledgement controls.\n'
