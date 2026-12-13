#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 022

if [[ $# != 4 || -e $4 || -L $4 ]]; then
    printf 'Usage: %s VERIFIED_KERNEL_EXPORT SYSTEM_MODULE_NAMES VENDOR_MODULE_NAMES NEW_DLKM_DIR\n' "${0##*/}" >&2
    exit 64
fi

output=$(realpath -m -- "$4")
image_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d "${output%/*}/gbos-dlkm.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -- "$work/output"
bash "$image_dir/stage-googlebookos-modules.sh" "$1" "$2" "$work/output/system_dlkm"
bash "$image_dir/stage-googlebookos-modules.sh" "$1" "$3" "$work/output/vendor_dlkm"

system=$work/output/system_dlkm/lib/modules
vendor=$work/output/vendor_dlkm/lib/modules
shopt -s nullglob
{
    for path in "$system"/*.ko; do
        printf '%s /system/lib/modules\n' "${path##*/}"
    done
    for path in "$vendor"/*.ko; do
        name=${path##*/}
        if [[ -f $system/$name ]]; then
            cmp -- "$system/$name" "$path"
            rm -- "$path"
        else
            printf '%s /vendor/lib/modules\n' "$name"
        fi
    done
} > "$work/owners"

# Android libmodprobe reads the text indexes through these symlink paths.
# Keep cross-partition dependency entries even when the module file is shared.
for directory in "$system" "$vendor"; do
    awk '
        FILENAME == ARGV[1] { owner[$1] = $2; next }
        {
            for (i = 1; i <= NF; i++) {
                name = $i
                sub(/:$/, "", name)
                if (!(name in owner)) {
                    printf "Unstaged DLKM dependency %s\n", name > "/dev/stderr"
                    exit 1
                }
                $i = owner[name] "/" $i
            }
            print
        }
    ' "$work/owners" "$directory/modules.dep" > "$work/modules.dep"
    mv -- "$work/modules.dep" "$directory/modules.dep"
    rm -f -- "$directory"/modules.*.bin "$directory/modules.order"
done
mv -nT -- "$work/output" "$output"
[[ ! -d $work/output ]]
printf 'Staged signed system_dlkm and vendor_dlkm module trees in %s.\n' "$output"
