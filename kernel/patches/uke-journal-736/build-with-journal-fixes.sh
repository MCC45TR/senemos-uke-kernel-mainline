#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
tree=$(realpath -e -- "$1")
shift
(cd "$assets"; sha256sum --strict --check SHA256SUMS)
cd "$tree"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
files=(sound/core/pcm_drm_eld.c drivers/gpu/drm/msm/dp/dp_display.c drivers/net/wireless/ath/ath11k/core.c)
sha256sum -- "${files[@]}" >"$work/base.sha256"
cat "$assets"/000{1,2,3}-*.patch >"$work/bundle.patch"
git apply --check --whitespace=error "$work/bundle.patch"
git apply --whitespace=error "$work/bundle.patch"
restore() {
    local status=$?
    trap - EXIT
    if git apply --reverse --whitespace=error "$work/bundle.patch" &&
       sha256sum --strict --quiet --check "$work/base.sha256"; then
        rm -rf -- "$work"
    else
        printf 'Inspect source restoration data in %s\n' "$work" >&2
        status=44
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum -- "${files[@]}" >"$work/patched.sha256"
"$@"
sha256sum --strict --quiet --check "$work/patched.sha256"
