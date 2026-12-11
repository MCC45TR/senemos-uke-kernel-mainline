#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export LC_ALL=C

[[ $# -ge 3 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
cd "$tree"

patch=$assets/0001-input-nt36532-consume-watchdog-on-retry.patch
sha256sum --check --strict "$assets/preimages.sha256"
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"
restore() {
    local result=$?

    trap - EXIT
    git apply --reverse --whitespace=error "$patch" &&
        sha256sum --check --strict "$assets/preimages.sha256" || result=1
    exit "$result"
}
trap restore EXIT

sha256sum --check --strict "$assets/postimages.sha256"
CC=gcc bash "$assets/check.sh" "$tree"
"$@"
