#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
ulimit -c 0
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
cd "$1"
sha256sum --strict -c "$here/lifecycle.sha256"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
while read -r path functions; do
    for name in $functions; do
        awk -v needle="^static [a-z]+ $name[(]" '
            $0 ~ needle {inside=1; found++}
            inside {print}
            /^};?$/ && inside {inside=0}
            END {exit (inside || found!=1)}
        ' "$path"
    done
done <"$here/lifecycle.list" >"$work/driver.inc"
"${CC:-gcc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$work" "$here/lifecycle.c" -o "$work/test"
"$work/test"
