#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
root=$1
layer=$(cd -- "$(dirname -- "$0")" && pwd -P)
src=$root/drivers/input/touchscreen/nt36532-uke
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
sed -n '/^int nvt_uke_decode(/,/^int nvt_uke_watchdog(/{ /^int nvt_uke_watchdog(/!p; }' \
    "$src/nt36532-uke-protocol.c" > "$stage/decode.inc"
sed -n '/^static void nvt_read_contacts(/,/^static void nvt_poll_worker(/{ /^static void nvt_poll_worker(/!p; }' \
    "$src/nt36532-uke-spi.c" > "$stage/read-scan.inc"
test -s "$stage/decode.inc"
test -s "$stage/read-scan.inc"
"${CC:-clang}" -std=gnu11 -O2 -Wall -Wextra -Werror -I "$stage" "$layer/touch.c" -o "$stage/check"
"$stage/check"
