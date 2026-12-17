#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise IKCONFIG parsing in isolation. No package or executable is built.
set -Eeuo pipefail
export LC_ALL=C
umask 077
tool=$(realpath -e -- "$(dirname -- "$0")/../../tools/build/verify-image-config.sh")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
image() {
    head -c 56 /dev/zero
    printf 'ARM\144\0\0\0\0IKCFG_ST'
    gzip -n -c "$1"
    printf 'IKCFG_ED\0'
}
reject() {
    if bash "$tool" "$1" "$2" >log 2>&1; then
        echo "Accepted invalid Image/config pair $1 $2" >&2
        exit 1
    fi
}
printf '%s\n' CONFIG_IKCONFIG=y CONFIG_ARM64=y CONFIG_MODULE_SIG_FORCE=y \
    'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' > config
image config > good
bash "$tool" good config
pin=$(sha256sum <config |cut -d' ' -f1)
bash "$tool" --read-pinned good "$pin" |cmp - config
if bash "$tool" --read-pinned good "$(printf '%064d' 0)" >out;then exit 1;fi
[[ ! -s out ]]
sed 's/binder,hwbinder,vndbinder//' config > other
reject good other
cat good good > twice
reject twice config
head -c -9 good > truncated
reject truncated config
sed 's/IKCFG_ED/IKCFG_ST/' good > repeated
reject repeated config
sed 's/ARMd/ARMe/' good > wrong-arch
reject wrong-arch config
sed '/^CONFIG_MODULE_SIG_FORCE=/d' config > unsigned
image unsigned > relaxed
reject relaxed unsigned
cp good damaged
printf '\x00' | dd of=damaged bs=1 seek=72 conv=notrunc status=none
reject damaged config
