#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
source_file=${1:?Pass the prepared qcom_battmgr.c}
dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT
awk '
    /^#define (NOTIF_|BATTMGR_UKE_STATUS_PUBLISH_MS)/ { print; next }
    /^static (bool|void|int) qcom_battmgr_(uke_battery_status_active|uke_battery_status_worker|uke_notify_battery_status|notification|pdr_notify|uke_stop|suspend|resume)\(/ { selected=1; functions++ }
    selected { print }
    selected && /^}/ { selected=0 }
    END { if (functions != 8 || selected) exit 1 }
' "$source_file" > "$work/implementation.inc"
"${CC:-gcc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$work" \
    "$dir/battery-status-publication.c" -o "$work/check"
"$work/check"
