#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
ulimit -c 0
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
tree=$(realpath -e "$1")
parent=$(realpath -e "${2:-$tree}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
flags=()
for f in "$tree/init/main.c" "$parent/init/main.c"; do
    sed -n '/^static char \* __init uke_bootconfig_copy(/,/^}/p' "$f" >align.h
    test "$(grep -c '^static char' align.h)" = 1
    for cc in gcc clang; do
        "$cc" -I. -I"$tree/tools/bootconfig/include" -O2 -Wall -Werror \
            -fsanitize=undefined -fno-sanitize-recover=all \
            -c "$here/test.c" "$tree/lib/bootconfig.c" "${flags[@]}"
        gcc -fsanitize=undefined test.o bootconfig.o -o test
        ./test
    done
    flags=(-DORIGINAL)
    [[ $# == 2 ]] || break
done
