#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
(( $# >= 2 ))
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
root=$(realpath -e -- "$1")
shift
cd "$root"
export GIT_CEILING_DIRECTORIES="$(dirname "$root")"
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$assets/before.sha256"
patches=("$assets"/[0-9]*.patch)
mapfile -t files < <(cut -c67- "$assets/before.sha256")
git apply --numstat "${patches[@]}" | cut -f3- | sort | cmp - <(printf '%s\n' "${files[@]}")
git apply --check --whitespace=error-all "${patches[@]}"
tmp=$(mktemp -d)
cp -p --parents -- "${files[@]}" "$tmp/"
restore() {
    local rc=$? file
    trap - EXIT HUP INT TERM
    for file in "${files[@]}"; do
        cp -p -- "$tmp/$file" "$file" || rc=1
    done
    if sha256sum -c --strict "$assets/before.sha256"; then
        rm -rf -- "$tmp"
    else
        printf 'Restore failed, retained %s\n' "$tmp" >&2
        rc=1
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
git apply --whitespace=error-all "${patches[@]}"
sha256sum -c --strict "$assets/after.sha256"
CC=gcc bash "$assets/check.sh" "$root"
"$@"
sha256sum -c --strict "$assets/after.sha256"
