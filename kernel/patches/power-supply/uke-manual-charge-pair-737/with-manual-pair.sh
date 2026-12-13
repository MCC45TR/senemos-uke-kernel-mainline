#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
tree=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
[[ $# -gt 0 ]]
cd "$tree"
sha256sum -c --strict "$assets/pre.sha256"
git apply --check --whitespace=error "$assets/manual-pair.patch"
git apply --whitespace=error "$assets/manual-pair.patch"
cleanup()
{
    result=$?
    trap - EXIT
    if ! git apply -R --whitespace=error "$assets/manual-pair.patch" ||
       ! sha256sum -c --strict "$assets/pre.sha256"; then
        result=1
    fi
    exit "$result"
}
trap cleanup EXIT
sha256sum -c --strict "$assets/post.sha256"
bash "$assets/test-manual-pair.sh" drivers/power/supply/qcom_battmgr.c
"$@"
