#!/usr/bin/bash
# SPDX-License-Identifier: BSD-3-Clause-Clear
set -euo pipefail
export LC_ALL=C
[[ $# == 1 ]]
net=$(realpath -e -- "$1")/drivers/net/wireless/ath/ath11k
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
{
    cat fixture.h
    awk '/^#define (WMI_PNO_MAX_NETW_CHANNELS_EX|WMI_PNO_MAX_SUPP_NETWORKS|WLAN_SCAN_PARAMS_MAX_SSID|WMI_(ACTIVE|PASSIVE)_MAX_CHANNEL_TIME|WOW_MAX_PATTERN_SIZE)[[:space:]]/ {print}
         /^#define WOW_(HDR_LEN|MAX_REDUCE)[[:space:]]/ {print; getline; print}
         /^(struct (wmi_ssid|wmi_network_type|wmi_pno_scan_req)|enum wmi_ssid_bcast_type) [{]$/ {keep=1}
         keep {print}
         keep && /^}/ {keep=0; n++}
         END{if(n!=4)exit 1}' "$net/wmi.h"
    cat transport.inc
    awk '/^void ath11k_wow_convert_8023_to_80211\(/ ||
         /^static int ath11k_(wmi_pno_check_and_convert|vif_wow_set_nlo|wow_nlo_cleanup)\(/ {keep=1}
         keep {print}
         keep && /^}/ {keep=0; n++}
         END{if(n!=4)exit 1}' "$net/wow.c"
    cat tests.inc
} > "$out/check.c"
"${CC:-gcc}" -std=gnu11 -Wall -Werror -O2 -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
    -fno-sanitize-recover=all "$out/check.c" -o "$out/check"
"$out/check"
