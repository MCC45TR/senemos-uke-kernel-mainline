#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0+
set -euo pipefail
export LC_ALL=C

[[ $# -ge 3 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
cd "$tree"

file=drivers/gpu/drm/display/drm_bridge_connector.c
patch=$assets/0002-drm-bridge-discard-superseded-dp-probe.patch
[[ -f $file && ! -L $file ]]
sha256sum --check --strict "$assets/preimages.sha256"
git apply --check --whitespace=error "$patch"

saved=$(mktemp)
cp -p -- "$file" "$saved"
restore() {
    local result=$?

    trap - EXIT
    if cp -p -- "$saved" "$file" && cmp -- "$saved" "$file"; then
        rm -f -- "$saved"
        exit "$result"
    fi
    printf 'HPD probe source restoration failed. Backup retained at %s\n' "$saved" >&2
    exit 1
}
trap restore EXIT

git apply --whitespace=error "$patch"
sha256sum --check --strict "$assets/postimages.sha256"
CC=gcc bash "$assets/check-hpd-probe.sh" "$file"
if command -v clang >/dev/null; then
    CC=clang bash "$assets/check-hpd-probe.sh" "$file"
fi
"$@"
