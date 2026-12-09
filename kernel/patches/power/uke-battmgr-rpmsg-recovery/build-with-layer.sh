#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

kernel=$(realpath -- "$1")
layer=$(realpath -- "$2")
shift 2
test "$#" -gt 0
cd "$kernel"
(cd "$layer"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$layer/preimage.sha256"
git apply --check --whitespace=error "$layer/change.patch"
git apply --whitespace=error "$layer/change.patch"
stage=''
cleanup() {
    git apply --reverse --whitespace=error "$layer/change.patch"
    [[ -z $stage ]] || rm -rf -- "$stage"
}
trap cleanup EXIT
sha256sum -c --strict "$layer/postimage.sha256"
stage=$(mktemp -d)
sed -n '/^static bool qcom_battmgr_uke_replacement_session(/,/^static void qcom_battmgr_enable_worker(/{ /^static void qcom_battmgr_enable_worker(/!p; }' \
    drivers/power/supply/qcom_battmgr.c > "$stage/recovery.inc"
test -s "$stage/recovery.inc"
clang -std=gnu11 -O1 -Wall -Wextra -Werror -I "$stage" "$layer/fixture.c" -o "$stage/check"
"$stage/check"
"$@"
git apply --reverse --check --whitespace=error "$layer/change.patch"
