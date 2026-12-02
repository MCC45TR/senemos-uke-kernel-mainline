#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply the DPU DSPP reservation series for the wrapped command, then restore.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
tree=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
[[ $tree != "$assets" ]]
(cd "$assets"; sha256sum --strict -c SHA256SUMS)
cd "$tree"
merged=$(mktemp)
trap 'rm -f -- "$merged"' EXIT
while IFS= read -r patch; do cat "$assets/$patch"; done < "$assets/series" > "$merged"
git apply --check --whitespace=error "$merged"
git apply --whitespace=error "$merged"
restore() {
    local status=$?
    trap - EXIT
    git apply --reverse --whitespace=error "$merged" || status=44
    if [[ $status == 44 ]]; then
        printf 'Source reversal needs examination with %s\n' "$merged" >&2
    else
        rm -f -- "$merged"
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
grep -Fq 'dspp_optional = !topology.num_dspp;' drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c
"$@"
