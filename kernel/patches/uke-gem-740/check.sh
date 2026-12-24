#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
ulimit -c 0
here=$(dirname "$(realpath -e "$0")")
src=$(realpath -e "$1")/drivers/gpu/drm/msm
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp "$here/pc-gem.c" "$tmp/"
{
    sed -n '/^static inline bool is_resident(/,/^}/p' "$src/msm_gem.h"
    sed -n '/^static int check_madv_locked(/,/^}/p; /^int msm_gem_make_resident_locked(/,/^}/p; /^static int msm_gem_object_mmap(/,/^}/p' "$src/msm_gem.c"
} > "$tmp/gem.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize=undefined \
    -fno-sanitize-recover=all "$tmp/pc-gem.c" -o "$tmp/check"
"$tmp/check"
