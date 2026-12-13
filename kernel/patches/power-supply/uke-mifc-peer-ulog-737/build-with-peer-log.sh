#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

(( $# >= 3 ))
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
kernel=$(realpath -e -- "$1")
shift
[[ $1 == -- ]]
shift
patch=$assets/0001-qcom-pmic-serve-uke-peer-log-on-demand.patch

cd -- "$kernel"
sha256sum --check --strict "$assets/pre.sha256"
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"
restore() {
    local status=$?
    trap - EXIT
    if ! git apply --reverse --check --whitespace=error "$patch" ||
       ! git apply --reverse --whitespace=error "$patch" ||
       ! sha256sum --check --strict "$assets/pre.sha256"; then
        printf '%s\n' 'Unable to restore the Qualcomm charger diagnostic source.' >&2
        status=1
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --check --strict "$assets/post.sha256"
bash "$assets/check.sh" "$kernel"
"$@"
