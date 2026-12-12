#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
here=$(dirname "$(realpath -e "$0")")
cd "$1"
u=drivers/usb/typec/ucsi
b=drivers/power/supply/qcom_battmgr.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp/definitions.h" "$tmp/functions.h" "$tmp/test"; rmdir "$tmp"' EXIT
{
    grep -E '^#define[[:space:]]+(UCSI_SET_UOR(_ROLE|_ACCEPT_ROLE_SWAPS)?|UCSI_CONNECTOR_NUMBER|UCSI_ENABLE_NTFY_CONNECTOR_CHANGE|UCSI_UKE_MIPPS|UCSI_CONSTAT_PWR_OPMODE_PD|UCSI_CONSTAT_PARTNER_TYPE_DFP|EVENT_PENDING)([[:space:]]|\()' "$u/ucsi.h"
    sed -n '/^enum uke_xm_status_property {/,/^};/p; /^#define UKE_XM_/p' "$b"
} > "$tmp/definitions.h"
{
    sed -n '/^static int ucsi_uke_mifc_host(/,/^}/p; /^static bool ucsi_uke_retry_init(/,/^}/p' "$u/ucsi.c"
    sed -n '/^static int qcom_battmgr_uke_mifc_\(initial_status\|preflight\|check_id\)(/,/^}/p' "$b"
} > "$tmp/functions.h"
grep -Fq 'wait_for_completion_timeout(&ucsi->response, 5 * HZ)' "$u/ucsi_glink.c"
grep -Fq 'uwork->uke_partner_generation != con->uke_partner_generation' "$u/ucsi.c"
grep -Fq 'ucsi_partner_task(con, ucsi_uke_mifc_host, 5, msecs_to_jiffies(500))' "$u/ucsi.c"
[[ $(grep -c 'ret = qcom_battmgr_uke_mifc_check_id(' "$b") == 2 ]]
compilers=(gcc clang)
if [[ ${2:-} == --syntax-only ]]; then compilers=(gcc); fi
for cc in "${compilers[@]}"; do
    args=(-O2 -std=gnu11 -Wall -Wextra -Werror -I"$tmp" "$here/test.c")
    if [[ ${2:-} == --syntax-only ]]; then
        "$cc" -fsyntax-only "${args[@]}"
    else
        "$cc" "${args[@]}" -o "$tmp/test"
        "$tmp/test"
    fi
done
