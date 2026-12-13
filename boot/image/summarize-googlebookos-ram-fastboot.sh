#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 4 && $1 =~ ^[ab]$ && $2 =~ ^[0-9]{1,3}$ && $3 =~ ^[a-f0-9]{64}$ && -s $4/usb-states.log ]] || exit 64
probe=false
fedora=false
returned_after_probe=false
acm=false
while IFS=' ' read -r _ identity label; do
    case "$identity $label" in
        '1d6b:0104 Uke GBOS RAM probe') probe=true ;;
        '1d6b:0104 Uke USB debug')
            fedora=true
            if [[ $probe == true ]]; then returned_after_probe=true; fi ;;
    esac
done < "$4/usb-states.log"
markers=$4/acm-markers.txt
if [[ -f $markers ]] && grep -q '^UKE_GBOS_RAM stage=pid1 release=' "$markers" &&
    grep -Fxq 'UKE_GBOS_RAM board=xiaomi,uke' "$markers"; then
    acm=true
fi
configuration_release=
configuration_role=
configuration_adsp=
configuration_pattern='^GBOS-PID1 xiaomi,uke ([A-Za-z0-9._+-]{1,64}) (otg|peripheral)( (verified|refused|unavailable))?$'
if [[ $probe == true && -f $4/probe-configuration.txt ]] &&
    [[ $(<"$4/probe-configuration.txt") =~ $configuration_pattern ]]; then
    configuration_release=${BASH_REMATCH[1]}
    configuration_role=${BASH_REMATCH[2]}
    configuration_adsp=${BASH_REMATCH[4]}
fi
jq -n --arg slot "$1" --arg hash "$3" --argjson status "$2" \
    --arg kernel_release "$configuration_release" --arg role "$configuration_role" --arg adsp "$configuration_adsp" \
    --argjson probe "$probe" --argjson fedora "$fedora" --argjson returned "$returned_after_probe" --argjson acm "$acm" '
    {original_slot:$slot,probe_sha256:$hash,fastboot_exit:$status,fastboot_acknowledged:($status==0),
     ram_probe_usb_seen:$probe,pid1_report_captured:$acm,fedora_usb_seen:$fedora,fedora_usb_after_probe:$returned,
     usb_configuration:(if $kernel_release == "" then null else
        {kernel_release:$kernel_release,usb_mode:$role} + (if $adsp == "" then {} else {adsp_firmware:$adsp} end) end)}'
[[ $returned_after_probe == true ]]
