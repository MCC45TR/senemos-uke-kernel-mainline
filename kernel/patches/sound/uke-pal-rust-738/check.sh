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
sed -n '/^extern u32 uke_fs19xx_pal_model/p; /^extern u32 uke_fs19xx_pal_r25/p; /^static int uke_rb_observe(/,/^}/p' \
    "$p/uke-fs19xx-readback.c" > "$tmp/observe.inc"
sed -n '/^int q6apm_fs19xx_read_r25(/,/^}/p; /^int q6apm_fs19xx_prepared_r25(/,/^}/p' "$p/uke-fs19xx-readback.c" > "$tmp/r25.inc"
sed -n '/^static int fs19xx_temperature_get(/,/^}/p' "$p/uke-fs19xx-enable-control.h" > "$tmp/model.inc"
sed -n '/^static const char \* const fs19xx_model_names/,/^};/p; /^static int fs19xx_model_get(/,/^}/p; /^static int fs19xx_r25_get(/,/^}/p' \
    "$p/uke-fs19xx-runtime.c" >> "$tmp/model.inc"
sed -n '/^extern u32 uke_fs19xx_pal_separation/,/^static int fs19xx_separation_info/{ /^static int fs19xx_separation_info/!p; }' "$p/uke-fs19xx-runtime.c" >> "$tmp/model.inc"
cc=("${CC:-gcc}" -std=gnu11 -O2 -fPIC -Wall -Wextra -Werror -I"$tmp" -I"$p" "$assets/packet-test.c")
case $2 in
    --syntax) "${cc[@]}" -fsyntax-only ;;
    --copr)
        "${cc[@]}" -c -o "$tmp/packet-test.o"
        rustc --edition=2021 --test -Dwarnings -O "$assets/tests.rs" \
            -C relocation-model=pic -C linker=clang -C link-arg=-fuse-ld=lld \
            -C link-arg=-Wl,-z,text \
            -C "link-arg=$tmp/packet-test.o" -o "$tmp/test"
        readelf -h "$tmp/test" | grep -E "Type:[[:space:]]+DYN"
        readelf -d "$tmp/test" > "$tmp/test.dynamic"
        if grep -qw TEXTREL "$tmp/test.dynamic"; then exit 1; fi
        "$tmp/test"
        ;;
    *) exit 2 ;;
esac
