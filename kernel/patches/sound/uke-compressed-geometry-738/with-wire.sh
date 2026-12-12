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
file=sound/soc/qcom/qdsp6/audioreach.c
patch=$assets/0001-audioreach-size-compressed-descriptors.patch
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$assets/before.sha256"
[[ $(git apply --numstat "$patch" | cut -f3-) == "$file" ]]
git apply --check --whitespace=error-all "$patch"
tmp=$(mktemp -d)
cp -p -- "$file" "$tmp/original"
restore() {
    local rc=$?
    trap - EXIT HUP INT TERM
    if cp -p -- "$tmp/original" "$file" && sha256sum -c --strict "$assets/before.sha256"; then
        rm -rf -- "$tmp"
    else
        printf 'AudioReach restore failed, retained %s\n' "$tmp" >&2
        rc=1
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
git apply --whitespace=error-all "$patch"
sha256sum -c --strict "$assets/after.sha256"
CC=gcc bash "$assets/test-wire.sh" "$root"
"$@"
sha256sum -c --strict "$assets/after.sha256"
