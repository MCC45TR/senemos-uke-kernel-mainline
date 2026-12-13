#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# -ge 4 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
manual_pair_assets=$(realpath -e -- "$3")
shift 3

patch=$assets/manual-pair-pack-temperature.patch
driver=drivers/power/supply/qcom_battmgr.c
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
(cd "$manual_pair_assets"; sha256sum -c --strict "$assets/fixture-pre.sha256")

cd "$tree"
sha256sum -c --strict "$assets/pre.sha256"
git apply --check --whitespace=error "$patch"
fixture=$(mktemp -d)
trap 'find "$fixture" -depth -delete' EXIT
cp -- "$manual_pair_assets"/{test-manual-pair.sh,manual-pair-fixture.c} "$fixture/"
(cd "$fixture"; git apply --whitespace=error "$assets/temperature-fixture.patch")
git apply --whitespace=error "$patch"

restore()
{
    local result=$?
    trap - EXIT
    if ! git apply -R --whitespace=error "$patch" ||
       ! sha256sum -c --strict "$assets/pre.sha256"; then
        result=74
    fi
    find "$fixture" -depth -delete || result=74
    exit "$result"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

sha256sum -c --strict "$assets/post.sha256"
bash "$fixture/test-manual-pair.sh" "$tree/$driver"
"$@"
sha256sum -c --strict "$assets/post.sha256"
