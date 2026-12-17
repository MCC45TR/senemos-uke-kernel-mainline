#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only. Inspect the exact transport inputs and packaged policy offline.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 ]] || { echo "Usage: $0 LINUX QTEE_INPUTS PRODUCT_OUT ANDROID_LIBSEPOL" >&2;exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
linux=$(realpath -e "$1")
inputs=$(realpath -e "$2")
product=$(realpath -e "$3")
lib=$(realpath -e "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
pin=3bf3a0bbf6102a58c4d8926b302ea58a6ed4ff5c01d3a8e6e07fcc099f85771b
(cd "$inputs"
 echo "$pin  inputs.sha256" |sha256sum --check --strict --quiet -
 sha256sum --check --strict --quiet inputs.sha256)
profile=$here/../../boot/android17/penguin
(cd "$product";sha256sum --strict --quiet -c "$profile/qtee/transport.sha256")
# Match the packaged policy and transport digests from verify-storage.sh.
report=$product/vendor-storage.json
policy=odm/etc/selinux/precompiled_sepolicy
while read -r digest file;do
    jq -e --arg file "$file" --arg digest "$digest" '.qtee_files[$file].sha256 == $digest' "$report" >/dev/null
done <"$profile/qtee/transport.sha256"
expected=$(jq -er --arg file "$policy" '.qtee_files[$file].sha256' "$report")
[[ $expected =~ ^[a-f0-9]{64}$ ]]
(cd "$product";echo "$expected  $policy" |sha256sum --strict --quiet -c -)
compile_layout() {
    local name=$1 target=$2 dir=$3
    shift 3
    [[ -f $dir/linux/tee.h ]]
    clang --target="$target" -std=c11 -Wall -Werror -ffreestanding -nostdinc         -I"$dir" -isystem "$inputs/bionic/uapi" "$@" -c "$here/android17-penguin-qtee-abi.c" -o "$name.o"
    llvm-objcopy --dump-section ".uke_tee=$name.bin" "$name.o"
    [[ -s $name.bin ]]
}
compile_layout qcomtee aarch64-linux-android35 "$inputs/qcomtee/src"
compile_layout mink aarch64-linux-android35 "$inputs/minkadaptor/src" -DMINKADAPTOR
compile_layout senemos aarch64-linux-gnu "$linux/include/uapi" -DSENEMOS -D__EXPORTED_HEADERS__
cmp qcomtee.bin mink.bin
cmp qcomtee.bin senemos.bin
sha256sum senemos.bin
echo 'PASS ARM64 QTEE endpoint, shared memory, object invocation and callback layouts'
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$lib/include"     "$here/android17-firmware-policy.cpp" -Wl,--gc-sections "$lib/src/libsepol.a" -o policy-check
./policy-check --qtee "$product/$policy"
