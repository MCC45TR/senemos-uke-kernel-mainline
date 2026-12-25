#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root=$(realpath -e "$1")
cd "$(dirname "$0")"
sha256sum -c --quiet --strict SHA256SUMS
(cd "$root"; sha256sum --quiet -c "$OLDPWD/after.sha256")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sed -n '/^static unsigned int uke_floor_for_mode(/,/^}/p; /^static int uke_floor_validate(/,/^}/p' \
    "$root/drivers/gpu/drm/msm/disp/dpu1/dpu_encoder.c" >"$tmp/floor-under-test.h"
"${CC:-gcc}" -O2 -Wall -Wextra -Werror -I"$tmp" floor.c -o "$tmp/check"
"$tmp/check"
