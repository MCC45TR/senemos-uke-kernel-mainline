#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
root=$(realpath -e -- "$1")
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
function check_source() {
    "${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
        -fno-sanitize-recover=all "$tmp/$1.c" -o "$tmp/$1"
    "$tmp/$1"
}
{
    cat dp.h
    sed -n '/^static ssize_t uke_dp_stream_state_show(/,/^}/p' "$root/drivers/gpu/drm/msm/dp/dp_display.c"
    cat dp.inc
} > "$tmp/dp.c"
check_source dp
{
    cat gem.h
    awk '/^static (void|int|struct page \*\*) ?(sync_for_device|sync_for_cpu|get_pages|put_pages)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if (n!=4) exit 1}' "$root/drivers/gpu/drm/msm/msm_gem.c"
    cat gem.inc
} > "$tmp/gem.c"
check_source gem
