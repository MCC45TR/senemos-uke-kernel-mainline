#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Refresh Source5 and Source6 together, preserving all other locked assets.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -d $1 && -d $2 ]] || { echo "Usage: $0 PARENT_SOURCES OUTPUT_DIRECTORY" >&2; exit 2; }
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e "$1") output=$(realpath -e "$2")
archive=senemos-uke-boot-recipe.tar.xz
lock=boot-payload.json
for name in "$archive" "$lock"; do [[ ! -e $output/$name && ! -L $output/$name ]]; done
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
tar -xJf "$parent/$archive"
cmp boot-recipe/lock.json "$parent/$lock"
validate() (
    cd boot-recipe
    jq -r '.source_assets[] | .sha256 + "  " + .path' lock.json | sha256sum --quiet --strict -c -
)
validate
before=7d6ea987cdc9114512d7300f7a935363fc35737d98f4814748ac73efd558214b
after=cf8057c7af6e6aff1fef60f9422ff58a3f62be123075970e1647213a145d2278
path=boot-recipe/src/boot/make-initramfs-cpio.sh
echo "$before  $path" | sha256sum -c --strict -
git apply --no-index --whitespace=error-all "$here/cpio-metadata.patch"
echo "$after  $path" | sha256sum -c --strict -
bash -n "$path"
[[ $(grep -Fc "$before" boot-recipe/lock.json) == 1 ]]
sed -i "s/$before/$after/" boot-recipe/lock.json
validate
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -cJf "$output/$archive" boot-recipe
install -m644 boot-recipe/lock.json "$output/$lock"
