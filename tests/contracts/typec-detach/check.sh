#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
assets=$(dirname "$(realpath -e "$0")")
temp=$(mktemp -d)
trap 'rm -f "$temp/worker.h" "$temp/test"; rmdir "$temp"' EXIT
sed -n -e '/^#define UKE_ALTMODE_.*RETR/p' \
    -e '/^static void pmic_glink_altmode_worker(/,/^}/p' "$1" > "$temp/worker.h"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -I"$temp" "$assets/check.c" -o "$temp/test"
"$temp/test"
