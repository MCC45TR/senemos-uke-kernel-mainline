#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect private development outputs without mounting partitions. The
# original product rules are pinned. Observed image hashes are not trust roots.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]] || { echo "Usage: $0 PRODUCT_OUT" >&2;exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$here/../lineage/storage.json
pin=82828bfb9413bd97e366e14976870d674116ece3d7439688eccec9c57bde6256
cd -- "$1"
work=$(mktemp -d "$PWD/.storage-check.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
digest() { sha256sum <"$1" | cut -d' ' -f1; }
cp "$profile" "$work/input.json"
[[ $(digest "$work/input.json") == "$pin" ]]
declare -A raw=() files=()
for part in vendor odm;do
    file=$part.img
    [[ -f $file && ! -L $file && -s $file && $(stat -c%s "$file") -le 4294967296 ]]
    files[$part]=$(digest "$file")
    if [[ $(od -An -N4 -tx1 "$file"|tr -d ' ') == 3aff26ed ]];then
        # Bound both conversion size and scratch use on the output filesystem.
        block=$(od -An -j12 -N4 --endian=little -tu4 "$file")
        count=$(od -An -j16 -N4 --endian=little -tu4 "$file")
        (( block == 4096 && count > 0 && count <= 1048576 ))
        (( $(df -B1 --output=avail .|tail -1) > block*count+1073741824 ))
        (ulimit -f 4194304; simg2img "$file" "$work/$file")
        (( $(stat -c%s "$work/$file") == block*count ))
    else
        # Keep raw images on the same filesystem without copying gigabytes.
        ln -- "$file" "$work/$file"
    fi
    raw[$part]=$(digest "$work/$file")
done
jq --arg vendor "${raw[vendor]}" --arg odm "${raw[odm]}" \
    '.logical_partitions={vendor:$vendor,odm:$odm}' "$work/input.json" >"$work/profile.json"
bash "$here/../../initramfs/android/android17-storage.sh" verify-images \
    "$work/profile.json" "$(digest "$work/profile.json")" "$work" "$work/checked"
for part in vendor odm; do [[ $(digest "$part.img") == "${files[$part]}" ]];done
jq --arg source "$pin" --arg vendor "${files[vendor]}" --arg odm "${files[odm]}" \
    '. + {scope:"penguinos-development-storage", source_profile_sha256:$source,
          build_files_sha256:{"vendor.img":$vendor,"odm.img":$odm}}' "$work/checked/vendor-storage.json"
