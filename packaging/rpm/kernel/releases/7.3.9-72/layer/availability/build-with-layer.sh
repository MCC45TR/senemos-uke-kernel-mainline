#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply after the port-wake layer, passed as argument three.
set -euo pipefail
kernel=$(realpath -e "$1")
layer=$(realpath -e "$2")
parent=$(realpath -e "$3")
shift 3
test "$#" -gt 0
cd "$kernel"
(cd "$layer"; sha256sum --strict -c SHA256SUMS)
sha256sum --strict -c "$layer/preimage.sha256"
git apply --check --whitespace=error "$layer/change.patch"
git apply --whitespace=error "$layer/change.patch"
restore() {
    local result=$?
    trap - EXIT
    git apply -R --whitespace=error "$layer/change.patch" &&
        sha256sum --strict -c "$layer/preimage.sha256" || result=1
    exit "$result"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --strict -c "$layer/postimage.sha256"
bash "$layer/check.sh" "$kernel" "$parent"
"$@"
sha256sum --strict -c "$layer/postimage.sha256"
