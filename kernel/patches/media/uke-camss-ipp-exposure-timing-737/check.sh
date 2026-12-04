#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
driver=$1/drivers/media/platform/qcom/camss/camss-csid-gen3.c
fixture=$2
temp=$(mktemp -d)
trap 'rm -f -- "$temp/fixture-driver.inc" "$temp/fixture"; rmdir -- "$temp"' EXIT
awk '
    /^#define CSID_860_IPP_(SOF|EOF|FRAME_ID)/ {print}
    /^static (u64 csid_7675_tick|void csid_7675_trace_ipp_done)\(/ {record=1}
    record {print}
    record && /^}/ {record=0}
' "$driver" > "$temp/fixture-driver.inc"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -O2 \
    -I"$temp" -o "$temp/fixture" "$fixture"
ulimit -c 0
"$temp/fixture"
