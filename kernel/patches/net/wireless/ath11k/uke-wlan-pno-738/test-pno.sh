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

{
    sed '/^#define U8_MAX/,$d' fixture.h
    sed -n '/^enum ath11k_twt_stat {/,/^};/p' "$net/core.h"
    sed -n '/^#define WMI_TLV_CMD(/p; /^struct wmi_tlv {/,/^} __packed;/p
        /^#define WMI_TLV_\(LEN\|TAG\)[[:space:]]/p
        /^enum wmi_tlv_tag {/,/^};/p
        /^struct wmi_mac_addr {/,/^} __packed;$/p
        /^struct wmi_twt_pdev_event {/,/^} __packed;/p
        /^struct wmi_twt_add_dialog_event {/,/^} __packed;/p' "$net/wmi.h"
    echo 'enum {'
    sed -n '/^[[:space:]]*WMI_GRP_TWT[[:space:]]*=/p
        /^[[:space:]]*WMI_TWT_ENABLE_EVENTID =/,/WMI_TWT_RESUME_DIALOG_EVENTID,/p' "$net/wmi.h"
    echo '};'
    cat twt.h
    echo 'static int'
    sed -n '/^ath11k_wmi_tlv_iter(/,/^}/p
        /^struct ath11k_twt_completion {/,/^};/p
        /^static int ath11k_wmi_twt_status_tlv(/,/^}/p
        /^static void ath11k_wmi_twt_event(/,/^}/p' "$net/wmi.c"
    sed -n '/^static const char ath11k_twt_names/,/^};/p
        /^static .* ath11k_mac_op_get_et_/,/^}/p' "$net/mac.c"
    cat twt.inc
} >"$out/twt.c"
"${CC:-gcc}" -std=gnu11 -Wall -Werror -O2 -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
    -fno-sanitize-recover=all "$out/twt.c" -o "$out/twt"
"$out/twt"
