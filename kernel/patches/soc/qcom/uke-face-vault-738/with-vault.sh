#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
(( $# >= 2 ))
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
cd -- "$1"
shift
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
dir=drivers/soc/qcom
file=$dir/uke-face-vault.c
mk=$dir/Makefile
[[ -f $mk && ! -L $mk && ! -e $file && ! -L $file ]]
! grep -q uke-face-vault "$mk" || exit 1
tmp=$(mktemp -d)
cp -p "$mk" "$tmp/"
cleanup() {
    local rc=$?
    trap - EXIT HUP INT TERM
    cp -p "$tmp/Makefile" "$mk" && cmp "$tmp/Makefile" "$mk" && rm -r -- "$tmp" || rc=1
    rm -f -- "$file" || rc=1
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT HUP TERM
install -m644 "$assets/uke-face-vault.c" "$file"
printf '\nobj-y += uke-face-vault.o\n' >> "$mk"
"$@"
cmp "$assets/uke-face-vault.c" "$file"
