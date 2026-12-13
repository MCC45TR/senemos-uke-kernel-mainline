#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
root=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
cd "$root"
(cd "$assets" && sha256sum -c --strict --quiet SHA256SUMS)
sha256sum --check --strict "$assets/preimages.sha256"
changes=("$assets"/{drm,audio,touch,usb,surround}.patch)
git apply --check --whitespace=error "${changes[@]}"
git apply --whitespace=error "${changes[@]}"
restore() {
    local ret=$?
    trap - EXIT
    git apply --reverse --whitespace=error "${changes[@]}" &&
        sha256sum --check --strict "$assets/preimages.sha256" || ret=1
    exit "$ret"
}
trap restore EXIT
sha256sum --check --strict "$assets/postimages.sha256"
CC=gcc bash "$assets/check.sh" "$root"
if command -v clang >/dev/null; then
    CC=clang bash "$assets/check.sh" "$root"
fi
"$@"
