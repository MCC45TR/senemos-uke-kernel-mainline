#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
kernel=$(realpath -e -- "$1")
layer=$(realpath -e -- "$2")
shift 2
test "$#" -gt 0
cd "$kernel"
(cd "$layer"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$layer/preimage.sha256"
scratch=$(mktemp -d)
applied=false
restore() {
    local result=$?
    trap - EXIT
    if "$applied"; then
        git apply --reverse --whitespace=error "$layer/change.patch" &&
            sha256sum -c --strict "$layer/preimage.sha256" || result=1
    fi
    rm -f -- "$scratch/observed-threshold.inc" "$scratch/fixture"
    rmdir -- "$scratch" || result=1
    exit "$result"
}
trap restore EXIT
git apply --check --whitespace=error "$layer/change.patch"
git apply --whitespace=error "$layer/change.patch"
applied=true
sha256sum -c --strict "$layer/postimage.sha256"
awk '
    /^static int qcom_battmgr_uke_observed_threshold\(/ { matches++ }
    matches == 2 { print }
    matches == 2 && /^}/ { exit }
' drivers/power/supply/qcom_battmgr_uke_control.h > "$scratch/observed-threshold.inc"
test -s "$scratch/observed-threshold.inc"
clang -std=gnu11 -Wall -Wextra -Werror -I "$scratch" "$layer/fixture.c" -o "$scratch/fixture"
"$scratch/fixture"
"$@"
