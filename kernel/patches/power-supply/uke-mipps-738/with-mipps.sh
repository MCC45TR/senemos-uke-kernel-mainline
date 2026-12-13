#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
[[ $# -ge 3 ]]
cd "$1"
mode=$2
shift 2
case "$mode" in
    --copr) options=() ;;
    --syntax-only) options=(--syntax-only) ;;
    *) exit 2 ;;
esac
(cd "$here"; sha256sum --strict --quiet -c SHA256SUMS)
sha256sum --strict --quiet -c "$here/pre.sha256"
patch=$here/mipps.patch
git apply --check --whitespace=error-all "$patch"
git apply --whitespace=error-all "$patch"
restore() {
    local status=$?
    trap - EXIT
    git apply --reverse --whitespace=error-all "$patch" || exit 74
    sha256sum --strict --quiet -c "$here/pre.sha256" || exit 74
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --strict --quiet -c "$here/post.sha256"
bash "$here/check.sh" "$PWD" "${options[@]}"
"$@"
sha256sum --strict --quiet -c "$here/post.sha256"
