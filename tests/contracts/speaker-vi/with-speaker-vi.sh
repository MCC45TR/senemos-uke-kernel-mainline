#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
cd "$tree"

p=sound/soc/qcom/qdsp6
patch=$assets/0111-qcom-keep-vi-read-within-five-blocks.patch
files=(uke-fs19xx-vi-port.c uke-fs19xx-vi-read.h)
for file in "${files[@]}"; do
    [[ -f $p/$file && ! -L $p/$file ]]
done
sha256sum --check --strict "$assets/preimages.sha256"
git apply --check --whitespace=error "$patch"
saved=$(mktemp -d)
for file in "${files[@]}"; do
    cp -p -- "$p/$file" "$saved/"
done
restore() {
    local result=$? file
    trap - EXIT
    for file in "${files[@]}"; do
        cp -p -- "$saved/$file" "$p/$file" || result=1
    done
    sha256sum --check --strict "$assets/preimages.sha256" || exit 1
    rm -rf -- "$saved"
    exit "$result"
}
trap restore EXIT
git apply --whitespace=error "$patch"
sha256sum --check --strict "$assets/postimages.sha256"
CC=gcc bash "$assets/check.sh"
if command -v clang >/dev/null; then
    CC=clang bash "$assets/check.sh"
fi
"$@"
