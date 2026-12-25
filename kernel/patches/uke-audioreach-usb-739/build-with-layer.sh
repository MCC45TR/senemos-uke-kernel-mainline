#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply after the matching compressed playback and SPF layers. No platform DT change.
set -euo pipefail
kernel=$(realpath -e "$1")
layer=$(realpath -e "$2")
shift 2
test "$#" -gt 0
cd "$kernel"
(cd "$layer"; sha256sum --strict -c SHA256SUMS)
sha256sum --strict -c "$layer/preimage.sha256"
git apply --check --whitespace=error "$layer/change.patch"
git apply --whitespace=error "$layer/change.patch"
restore() {
    local rc=$?
    trap - EXIT
    git apply -R --whitespace=error "$layer/change.patch" &&
        sha256sum --strict -c "$layer/preimage.sha256" || rc=1
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
sha256sum --strict -c "$layer/postimage.sha256"
bash "$layer/check.sh" "$kernel"
"$@"
