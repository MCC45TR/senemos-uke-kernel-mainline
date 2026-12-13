#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
root=$(realpath -e -- "$1")/drivers/media/platform/qcom
[[ -f "$root/uke-eva-hfi.h" ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$(dirname "$0")"
gcc -Wall -Wextra -Werror -std=gnu11 -UNDEBUG -O2 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$root" eva-hfi.c -o "$tmp/check"
"$tmp/check"
