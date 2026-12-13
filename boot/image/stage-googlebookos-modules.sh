#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 022

if [[ $# != 3 ]]; then
    printf 'Usage: %s VERIFIED_KERNEL_EXPORT EARLY_MODULE_NAMES NEW_VENDOR_RAMDISK_DIR\n' "$0" >&2
    exit 64
fi
artifact=$(realpath -e -- "$1")
load_list=$(realpath -e -- "$2")
output=$(realpath -m -- "$3")
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
[[ ! -e $output && ! -L $output && -s $load_list ]]
(cd "$artifact"; sha256sum -c --strict SHA256SUMS)
release=$(<"$artifact/kernel.release")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-googlebookos$ ]]

work=$(mktemp -d "${output%/*}/gbos-modules.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/source"
tar -xf "$artifact/modules.tar.zst" -C "$work/source" --no-same-owner --no-same-permissions
src=$work/source/lib/modules/$release
[[ -s $src/modules.dep && -f $src/modules.builtin && -f $src/modules.builtin.modinfo ]]
staging=$work/staging/lib/modules/$release
mkdir -p "$staging"
cp -- "$src"/modules.builtin{,.modinfo} "$staging/"
: > "$staging/modules.load"

declare -A installed=()
while IFS= read -r module || [[ -n $module ]]; do
    case "$module" in
        ''|'#'*) continue ;;
    esac
    [[ $module =~ ^[a-zA-Z0-9_-]+$ ]]
    closure=$(modprobe -C /dev/null -d "$work/source" -S "$release" --ignore-install --show-depends "$module")
    while read -r operation path extra; do
        case "$operation" in
            builtin) continue ;;
            insmod) [[ -z $extra && $path == "$src/kernel/"* && -f $path && ! -L $path ]] ;;
            *) printf 'Unsupported kmod dependency entry for %s\n' "$module" >&2; exit 1 ;;
        esac
        name=${path##*/}
        name=${name%.zst}
        name=${name%.xz}
        name=${name%.gz}
        [[ $name =~ ^[a-zA-Z0-9_.-]+\.ko$ ]]
        if [[ -v installed[$name] ]]; then
            [[ ${installed[$name]} == "$path" ]]
            continue
        fi
        case "$path" in
            *.zst) zstd -qdc -- "$path" > "$staging/$name" ;;
            *.xz) xz -dc -- "$path" > "$staging/$name" ;;
            *.gz) gzip -dc -- "$path" > "$staging/$name" ;;
            *.ko) install -m644 "$path" "$staging/$name" ;;
        esac
        bash "$root/tools/build/check-googlebookos-module.sh" "$artifact" "$staging/$name"
        printf '%s\n' "$name" >> "$staging/modules.load"
        installed[$name]=$path
    done <<< "$closure"
done < "$load_list"
cp -- "$staging/modules.load" "$staging/modules.order"
depmod -b "$work/staging" "$release"
for name in modules.dep modules.alias modules.softdep modules.load; do
    [[ -f $staging/$name ]]
done
mkdir -p "$work/ramdisk/lib"
mv -- "$staging" "$work/ramdisk/lib/modules"
mv -T -- "$work/ramdisk" "$output"
printf 'Staged %d signed %s modules in %s.\n' "${#installed[@]}" "$release" "$output"
