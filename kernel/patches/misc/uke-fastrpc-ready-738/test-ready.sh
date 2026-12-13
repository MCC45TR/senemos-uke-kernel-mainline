#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
src=$(realpath -e -- "$1")/drivers/misc/fastrpc.c
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
{
    cat fixture.h
    awk '/^static (int|void) fastrpc_(device_open|rpmsg_probe|rpmsg_remove)\(/ {copy=1}
         copy {print}
         copy && /^}/ {n++; copy=0}
         END {if(n!=3)exit 1}' "$src"
    cat tests.inc
} > "$tmp/probe.c"
"${CC:-gcc}" -O2 -Wall -Werror -std=gnu11 -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
    -fno-sanitize-recover=all "$tmp/probe.c" -o "$tmp/probe"
"$tmp/probe"

{
    awk '/^#define (FASTRPC_DSP_UTILITIES_HANDLE|DSP_UNSUPPORTED_API|FASTRPC_MAX_DSP_ATTRIBUTES|FASTRPC_MAX_DSP_ATTRIBUTES_LEN)[[:space:]]/ {print; n++}
         END {if(n!=4)exit 1}' "$src"
    cat capability.h
    awk '/^static int fastrpc_(get_info_from_dsp|get_info_from_kernel|get_dsp_info)\(/ {copy=1}
         copy {print}
         copy && /^}/ {n++; copy=0}
         END {if(n!=3)exit 1}' "$src"
    cat capability.inc
} > "$tmp/capability.c"
"${CC:-gcc}" -O2 -Wall -Werror -std=gnu11 -UNDEBUG -pthread -fsanitize="${SANITIZE:-undefined}" \
    -fno-sanitize-recover=all "$tmp/capability.c" -o "$tmp/capability"
"$tmp/capability"
