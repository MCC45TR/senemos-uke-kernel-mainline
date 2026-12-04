#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
(cd "$assets"; sha256sum --check --strict SHA256SUMS)
cd "$tree"
sha256sum --check --strict "$assets/preimages.sha256"
git apply --check --whitespace=error "$assets/change.patch"
git apply --whitespace=error "$assets/change.patch"
restore() {
    local result=$?
    trap - EXIT
    git apply --reverse --whitespace=error "$assets/change.patch" || result=74
    sha256sum --check --strict "$assets/preimages.sha256" || result=74
    exit "$result"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --check --strict "$assets/postimages.sha256"
bash "$assets/check-focus-session.sh" "$tree" "$assets"
"$@"
sha256sum --check --strict "$assets/postimages.sha256"
