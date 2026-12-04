#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Publish the fitted ancillary flash node for the wrapped command, then restore.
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
merged=$(mktemp)
applied=false
restore() {
    local status=$?

    trap - EXIT
    if [[ $applied == true ]] &&
        ! (git apply --reverse "$merged" && sha256sum --strict -c "$assets/preimages.sha256"); then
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
sha256sum --strict -c "$assets/postimages.sha256"
bash "$assets/check-flash-async.sh" "$tree"
bash "$assets/check-flash-thermal-unwind.sh" "$tree/drivers/leds/flash/leds-qcom-flash.c" "$assets/flash-thermal-unwind-fixture.c"
"$@"
sha256sum --strict -c "$assets/postimages.sha256"
