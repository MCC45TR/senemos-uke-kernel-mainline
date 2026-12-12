#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Produce the paired Source5/6 archives for the shared boot receipt change.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]] || { echo "Usage: $0 PARENT_SOURCES NEW_SOURCES" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
parent=$(realpath -e "$1")
out=$(realpath -e "$2")
src=senemos-uke-boot-recipe.tar.xz
lock=boot-payload.json
for name in "$src" "$lock"; do [[ ! -e "$out/$name" && ! -L "$out/$name" ]]; done
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
tar -xJf "$parent/$src"
cmp boot-recipe/lock.json "$parent/$lock"
check() (
    cd boot-recipe
    jq -r '.source_assets[] | .sha256 + "  " + .path' lock.json | sha256sum --quiet --strict -c -
)
check
path=boot-recipe/src/boot/build-payload.sh
before=9b36a41d2c82f1e6ef56df9c72338a001d97804922a38b53825f0e0ab13eeb3e
after=1e2edcb6d65ddae68ed94244a353e7ac2327a3ad0d4c36d595626813878650a7
echo "$before  $path" | sha256sum --strict -c -
git apply --whitespace=error-all "$repo/kernel/patches/boot/uke-shared-boot-receipt-738.patch"
echo "$after  $path" | sha256sum --strict -c -
bash -n "$path"
sed -i "s/$before/$after/" boot-recipe/lock.json
check
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -cJf "$out/$src" boot-recipe
install -m644 boot-recipe/lock.json "$out/$lock"
