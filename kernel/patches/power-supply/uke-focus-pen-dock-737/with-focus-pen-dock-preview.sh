#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
[[ $# -gt 0 ]]
pen_abi=Documentation/ABI/testing/sysfs-driver-qcom-battmgr-uke-focus-pen
patch=$assets/focus-pen-dock-preview.patch
cd "$tree"
[[ ! -e $pen_abi && ! -L $pen_abi ]]
sha256sum -c --strict "$assets/pre.sha256"
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"

cleanup()
{
    local result=$?
    trap - EXIT
    if ! git apply -R --whitespace=error "$patch" ||
       ! sha256sum -c --strict "$assets/pre.sha256" ||
       [[ -e $pen_abi || -L $pen_abi ]]; then
        result=1
    fi
    exit "$result"
}
trap cleanup EXIT
sha256sum -c --strict "$assets/post.sha256"
"$@"
