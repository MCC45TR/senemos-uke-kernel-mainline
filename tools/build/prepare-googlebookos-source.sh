#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 2 || ! $1 =~ ^(apply|check|files)$ || -z $2 ]]; then
    printf 'Usage: %s {apply|check|files} PREPARED_UKE_KERNEL_SRC\n' "$0" >&2
    exit 64
fi

source_tree=$(realpath -e -- "$2")
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
patches=(
    "$root/kernel/patches/boot/googlebookos/0001-arm64-uke-scope-fedora-root-selector.patch"
    "$root/kernel/patches/compatibility/googlebookos/0001-dm-bow-checkpoint-target.patch"
    "$root/kernel/patches/compatibility/googlebookos/0002-dm-default-key-for-fscrypt-metadata.patch"
    "$root/kernel/patches/compatibility/googlebookos/0003-dm-user-for-android-snapshots.patch"
    "$root/kernel/patches/compatibility/googlebookos/0004-dm-bow-fix-cached-first-block-and-device-lifetime.patch"
)
patch_cmd=(patch --strip=1 --fuzz=0 --no-backup-if-mismatch)

patch_paths() {
    sed -nE 's~^(--- a|\+\+\+ b)/([a-zA-Z0-9_./-]+)$~\2~p' "${patches[@]}" | sort -u
}

if [[ $1 == files ]]; then
    patch_paths
    exit 0
fi

scratch=$(mktemp -d)
applied=()
rollback() {
    local status=$? index
    trap - EXIT
    for ((index=${#applied[@]}-1;index>=0;index--)); do
        "${patch_cmd[@]}" -d "$source_tree" --reverse --force < "${applied[index]}" || status=1
    done
    rm -rf -- "$scratch"
    exit "$status"
}
trap rollback EXIT

# Some patches extend the same Makefile hunk. Unwind in series order on a
# disposable copy so a check also works on a fully prepared tree.
while IFS= read -r path; do
    mkdir -p -- "$scratch/$(dirname -- "$path")"
    if [[ -f $source_tree/$path ]]; then
        cp -p -- "$source_tree/$path" "$scratch/$path"
    fi
done < <(patch_paths)

next_patch=${#patches[@]}
for ((index=${#patches[@]}-1;index>=0;index--)); do
    patch_file=${patches[index]}
    if "${patch_cmd[@]}" -d "$scratch" --dry-run --reverse --force < "$patch_file" >/dev/null 2>&1; then
        "${patch_cmd[@]}" -d "$scratch" --silent --reverse --force < "$patch_file"
        continue
    fi
    if [[ $1 == check || $next_patch != "$((index + 1))" ]]; then
        printf 'GooglebookOS source does not contain the expected patch series at %s.\n' "${patch_file##*/}" >&2
        exit 1
    fi
    next_patch=$index
done

for ((index=0;index<${#patches[@]};index++)); do
    "${patch_cmd[@]}" -d "$scratch" --silent --batch --forward < "${patches[index]}"
done
for patch_file in "${patches[@]:next_patch}"; do
    "${patch_cmd[@]}" -d "$source_tree" --batch --forward < "$patch_file"
    applied+=("$patch_file")
done
applied=()
