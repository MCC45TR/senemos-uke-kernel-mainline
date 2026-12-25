#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
ulimit -c 0
here=$(dirname "$(realpath -e "$0")")
root=$(realpath -e "$1")
cam=$root/drivers/media/platform/qcom/camss
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp "$here/pc-camera.c" "$tmp/"
{
    sed -n '/^static inline bool camss_rdi860_packed_raw10(/,/^}/p' "$cam/camss-video.h"
    sed -n '/^static int camss_rdi860_prepare(/,/^}/p' "$cam/camss-video.c"
    sed -n '/^static void vfe_output_start_rdi(/,/^}/p' "$cam/camss-vfe-780.c"
} > "$tmp/rdi.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize=undefined \
    -fno-sanitize-recover=all "$tmp/pc-camera.c" -o "$tmp/check"
"$tmp/check"
cp "$here/pc-rpc.c" "$tmp/"
awk '/^static .*fastrpc_context_(schedule_put_work|save_interrupted|restore_interrupted)\(/ {copy=1}
     copy {print}
     copy && /^}/ {n++; copy=0}
     END {if(n!=3)exit 1}' "$root/drivers/misc/fastrpc.c" > "$tmp/rpc.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize=undefined \
    -fno-sanitize-recover=all "$tmp/pc-rpc.c" -o "$tmp/rpc"
"$tmp/rpc"
