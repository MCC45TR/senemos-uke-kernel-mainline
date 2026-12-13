#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")" && pwd -P)
p=sound/soc/qcom/qdsp6
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sed -n '/^#define UKE_VI_CHANNELS/,/^struct uke_vi_session \*uke_vi_session_open/{/^struct uke_vi_session \*uke_vi_session_open/d; p;}' \
    "$p/uke-fs19xx-vi-session.h" > "$tmp/actual-layout-types.inc"
sed -n '/^static void uke_vi_accumulate_halfword/,/^int uke_vi_session_close/{/^int uke_vi_session_close/d; p;}' \
    "$p/uke-fs19xx-vi-session.c" > "$tmp/actual-layout-sample.inc"
"${CC:-gcc}" -Wall -Wextra -Werror -std=gnu11 -UNDEBUG -O2 -I"$p" -I"$tmp" "$assets/check.c" -o "$tmp/check"
"$tmp/check"
