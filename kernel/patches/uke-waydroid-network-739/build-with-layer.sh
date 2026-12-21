#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# The generated mapper is also used for exact inverse checks after the link.
set -euo pipefail
assets=$(dirname "$(realpath "$0")")
(cd "$assets" && sha256sum --strict --quiet -c SHA256SUMS)
out=$(realpath -m "$1")
shift
image=$PWD/native-generated/uke-unified-boot-proof/boot/image
mapper=$image/prepare-android-device-mapper.sh
parent=$image/prepare-android-device-mapper-controllers.sh
test "$#" -gt 0 && test -f "$mapper" && test ! -L "$mapper" || exit 1
echo "47780f81a10d943e6cbe34927060ce44ae9a1731669e20fd04f258eaf1528990  $mapper" | sha256sum -c --strict
files=(netd-before.config netd-after.config waydroid-network.config)
for file in "$parent" "${files[@]/#/$image/}"; do
    [[ ! -e $file && ! -L $file ]]
done
cp -p -- "$mapper" "$parent"
restore() {
    local rc=$?
    trap - EXIT
    if ((rc)); then
        cp -p -- "$parent" "$mapper" || exit 45
        rm -f -- "$parent" "${files[@]/#/$image/}"
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
for file in "${files[@]}"; do install -m644 "$assets/$file" "$image/$file"; done
install -m755 "$assets/resolved-network.sh" "$mapper"
"$@"
bash "$assets/check-waydroid-network.sh" "$out/.config"
bash "$mapper" --verify "$out/.config"
