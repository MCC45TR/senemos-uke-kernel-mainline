#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(dirname "$(realpath "$0")")
cd "$1"
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp"/{types,links,cqm,serial,wmi-ids}.inc "$tmp/test"; rmdir "$tmp"' EXIT
git apply --reverse --check --whitespace=error "$here/change.patch"
a=drivers/net/wireless/ath/ath11k
sed -n '/^static int fw_devlink_create_devlink(/,/^}/p' drivers/base/core.c >"$tmp/links.inc"
sed -n '/^static bool qca_reset_with_closed_port(/,/^}/p; /^static int qca_regulator_init(/,/^}/p' drivers/bluetooth/hci_qca.c >"$tmp/serial.inc"
grep -Fq 'if (hu->serdev && !qca_reset_with_closed_port(hu))' drivers/bluetooth/hci_qca.c
grep -Fq 'Frame reassembly failed' drivers/bluetooth/hci_qca.c
grep -Fq 'if (changed & (BSS_CHANGED_CQM | BSS_CHANGED_ASSOC)' "$a/mac.c"
grep -Fq 'case WMI_RSSI_BREACH_EVENTID:' "$a/wmi.c"
grep -Fq '{ .min_len = sizeof(struct wmi_rssi_breach_event) }' "$a/wmi.c"
grep -Fq 'cancel_work_sync(&ar->cqm_work)' "$a/mac.c"
{
echo 'enum {'
grep -E '^[[:space:]]*WMI_GRP_MISC[[:space:]]+=' "$a/wmi.h"
grep -E '^#define WMI_TLV_CMD\(' "$a/wmi.h"
sed -n '/^[[:space:]]*WMI_ECHO_CMDID = /,/^[[:space:]]*WMI_RSSI_BREACH_MONITOR_CONFIG_CMDID,/p; /^[[:space:]]*WMI_ECHO_EVENTID = /,/^[[:space:]]*WMI_RSSI_BREACH_EVENTID,/p; /^[[:space:]]*WMI_TAG_LAST_RESERVED = /,/^[[:space:]]*WMI_TAG_RSSI_BREACH_EVENT,/p' "$a/wmi.h"
echo '};'
} > "$tmp/wmi-ids.inc"
{
sed -n '/^struct ath11k_cqm {/,/^};/p' "$a/core.h"
sed -n '/^struct wmi_mac_addr {/,/^} __packed;/p; /^#define WMI_RSSI_.*_0 BIT/p; /^struct wmi_rssi_breach_.* {/,/^} __packed;/p' "$a/wmi.h"
} > "$tmp/types.inc"
{
sed -n '/^int ath11k_wmi_config_cqm(/,/^}/p; /^static bool ath11k_cqm_take_event(/,/^}/p' "$a/wmi.c"
sed -n '/^static void ath11k_cqm_window(/,/^}/p; /^static void ath11k_mac_cqm_update(/,/^}/p' "$a/mac.c"
} > "$tmp/cqm.inc"
for compiler in gcc clang; do
    for test in links serial cqm; do
        "$compiler" -O2 -std=gnu11 -Wall -Wextra -Werror -I"$tmp" "$here/$test.c" -o "$tmp/test"
        "$tmp/test"
    done
done
