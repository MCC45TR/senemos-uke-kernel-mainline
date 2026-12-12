#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
assets=$(cd -- "$(dirname -- "$0")" && pwd)
cd "$1"
p=sound/soc/qcom/qdsp6
grep '  sound/soc/qcom/qdsp6/uke-fs19xx-protocol.h$' "$assets/preimages.sha256" |
    sha256sum --strict -c -
sha256sum --strict -c "$assets/postimages.sha256"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sed -n '/^extern bool uke_fs19xx_pal_encode/,/^}/p; /^int q6apm_fs19xx_prepare(/,/^}/p' "$p/uke-fs19xx-pal-runtime.c" > "$tmp/callback.inc"
[[ $(grep -c '^static int fs19xx_send(' "$tmp/callback.inc") == 1 ]]
sed -n '/^extern bool uke_fs19xx_pal_input/p; /^static int fs19xx_pal_get(/,/^}/p' \
    "$p/uke-fs19xx-runtime.c" > "$tmp/input.inc"
cc=("${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -I"$tmp" -I"$p" "$assets/packet-test.c")
case $2 in
    --syntax) "${cc[@]}" -fsyntax-only ;;
    --copr)
        "${cc[@]}" -c -o "$tmp/packet-test.o"
        rustc --edition=2021 --test -Dwarnings -O "$assets/tests.rs" \
            -C "link-arg=$tmp/packet-test.o" -o "$tmp/test"
        "$tmp/test"
        ;;
    *) exit 2 ;;
esac
