#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
assets=$(dirname "$(realpath -e -- "$0")")
cd "$1"
shift
dir=drivers/soc/qcom
mk=$dir/Makefile
early=boot-recipe/src/boot/early-modules.list
for path in "$mk" "$early"; do [[ -f $path && ! -L $path ]]; done
for path in "$dir/uke-hwkm-luks.c" "$dir/uke-luks.h"; do [[ ! -e $path && ! -L $path ]]; done
if grep -Fq 'uke-hwkm-luks' "$mk"; then exit 1; fi
tmp=$(mktemp -d)
cp -p "$mk" "$early" "$tmp/"
cleanup() {
    local rc=$?
    trap - EXIT INT TERM HUP
    cp -p "$tmp/Makefile" "$mk" && cmp "$mk" "$tmp/Makefile" || rc=1
    cp -p "$tmp/early-modules.list" "$early" && cmp "$early" "$tmp/early-modules.list" || rc=1
    rm -f -- "$dir/uke-hwkm-luks.c" "$dir/uke-luks.h"
    rm -r -- "$tmp"
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
install -m644 "$assets/uke-hwkm-luks.c" "$assets/uke-luks.h" "$dir/"
printf '\nobj-y += uke-hwkm-luks.o\n' >> "$mk"
for module in drivers/md/dm-mod lib/crypto/libmd5 drivers/md/dm-crypt; do
    grep -Fxq "$module.ko.zst" "$early" || echo "$module.ko.zst" >> "$early"
done
"$@"
cmp "$assets/uke-hwkm-luks.c" "$dir/uke-hwkm-luks.c"
cmp "$assets/uke-luks.h" "$dir/uke-luks.h"
