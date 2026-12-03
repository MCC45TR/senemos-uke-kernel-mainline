#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply the rear flash boot-order fix for the wrapped command, then restore.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 3 ]]
tree=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
[[ $tree != "$assets" ]]
(cd "$assets"; sha256sum --strict -c SHA256SUMS)
cd "$tree"
sha256sum --strict -c "$assets/preimages.sha256"
boot_source=arch/arm64/kernel/uke-abl.c
boot_preimage=$(sha256sum "$boot_source")
merged=$(mktemp)
applied=false
restore() {
    local status=$?

    trap - EXIT
    if [[ $applied == true ]] &&
        ! (git apply --reverse "$merged" && sha256sum --strict -c "$assets/preimages.sha256" &&
           [[ $(sha256sum "$boot_source") == "$boot_preimage" ]]); then
        printf 'Source reversal needs examination with %s\n' "$merged" >&2
        status=44
    else
        rm -f -- "$merged"
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
while IFS= read -r patch; do
    cat "$assets/$patch"
done < "$assets/series" > "$merged"
git apply --check --whitespace=error-all "$merged"
git apply --whitespace=error-all "$merged"
applied=true
[[ $(grep -Fxc '			ret = uke_camera_link_rear_flash(uke_fdt);' "$boot_source") == 1 ]]
sha256sum --strict -c "$assets/postimages.sha256"
"$@"
sha256sum --strict -c "$assets/postimages.sha256"
