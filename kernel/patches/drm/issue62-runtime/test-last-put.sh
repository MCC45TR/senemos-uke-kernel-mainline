#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
gem=$(realpath -e "$1")
out=$(realpath -m "$2")
fixture=$(dirname -- "$0")/test-last-put.c
mkdir -p "$out"
sed -n '/^void msm_gem_vma_get(/,/^}/p; /^void msm_gem_vma_put(/,/^}/p' "$gem" > "$out/vma-put.inc"
for compiler in gcc clang; do
    "$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror \
        -fsanitize=undefined -fno-sanitize-recover=undefined \
        -I"$out" "$fixture" -o "$out/test-$compiler"
    "$out/test-$compiler"
done
