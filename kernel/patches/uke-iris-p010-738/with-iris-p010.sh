#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
(( $# >= 2 ))
root=$(realpath -e -- "$1")
shift
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
file=drivers/media/platform/qcom/iris/iris_power.c
patch="$assets/0001-media-iris-account-for-cliffs-vp9-linear-output.patch"
cd "$root"
export GIT_CEILING_DIRECTORIES="$(dirname -- "$root")"
(cd "$assets";sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$assets/before.sha256"
[[ $(git apply --numstat "$patch" | cut -f3-) == "$file" ]]
git apply --check --whitespace=error "$patch"
tmp=$(mktemp -d)
cp -p -- "$file" "$tmp/parent"
restore() {
    local rc=$?
    trap - EXIT HUP INT TERM
    if cp -p -- "$tmp/parent" "$file" && cmp -- "$tmp/parent" "$file"; then
        rm -rf -- "$tmp"
    else
        printf 'Iris restoration failed, copy retained in %s\n' "$tmp" >&2
        rc=1
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' HUP INT TERM
git apply --whitespace=error "$patch"
sha256sum -c --strict "$assets/after.sha256"
for compiler in gcc clang;do
    CC="$compiler" bash "$assets/test-bandwidth.sh" "$root"
done
"$@"
sha256sum -c --strict "$assets/after.sha256"
