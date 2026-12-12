#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
(( $# >= 2 ))
root=$(realpath -e -- "$1")
shift
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
net=drivers/net/wireless/ath/ath11k
patch=$assets/0001-ath11k-track-network-detection-per-interface.patch
cd "$root"
export GIT_CEILING_DIRECTORIES="$(dirname -- "$root")"
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$assets/before.sha256"
git apply --numstat "$patch" | cut -f3- | cmp - <(printf '%s\n' "$net"/{core.h,mac.c,wmi.c,wmi.h,wow.c})
git apply --check --whitespace=error-all "$patch"
tmp=$(mktemp -d)
cp -p -- "$net"/{core.h,mac.c,wmi.c,wmi.h,wow.c} "$tmp/"
restore() {
    local rc=$?
    trap - EXIT HUP INT TERM
    if cp -p -- "$tmp"/{core.h,mac.c,wmi.c,wmi.h,wow.c} "$net/" &&
       sha256sum -c --strict "$assets/before.sha256"; then
        rm -rf -- "$tmp"
    else
        printf 'ath11k restoration failed, copies retained in %s\n' "$tmp" >&2
        rc=1
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' HUP INT TERM
git apply --whitespace=error-all "$patch"
sha256sum -c --strict "$assets/after.sha256"
CC=gcc bash "$assets/test-pno.sh" "$root"
"$@"
sha256sum -c --strict "$assets/after.sha256"
