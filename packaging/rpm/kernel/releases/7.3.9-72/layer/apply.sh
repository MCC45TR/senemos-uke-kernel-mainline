#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
d=$(dirname "$(realpath "$0")")
(cd "$d"; sha256sum --strict -c SHA256SUMS)
patches=("$d"/uke-soundwire-tx-startup.patch "$d"/uke-profile-do-not-reject-temporary-gpu-floor.patch "$d"/fade.patch "$d"/logcheck.patch "$d"/platform.patch)
git apply --check --whitespace=error "${patches[@]}"
git apply --whitespace=error "${patches[@]}"
restore() {
    local rc=$?
    trap - EXIT
    git apply --reverse --whitespace=error "${patches[@]}" || rc=1
    exit "$rc"
}
trap restore EXIT
sha256sum -c --strict "$d/postimage.sha256"
bash "$d/check.sh" "$PWD"
[[ $1 == bash && $2 == */build-with-devel.sh ]] || exit 1
bash "$d/gauge/build-with-layer.sh" "$PWD" "$d/gauge" bash "$d/cells/build-with-layer.sh" "$PWD" "$d/cells" bash "$d/fw/build-with-layer.sh" "$PWD" "$d/fw" bash "$d/extra/build-with-layer.sh" "$PWD" "$d/extra" bash "$d/port/build-with-layer.sh" "$PWD" "$d/port" bash "$d/availability/build-with-layer.sh" "$PWD" "$d/availability" "$d/port" bash "$d/release/build-with-layer.sh" "$PWD" "$d/release" bash "$d/sar/build-with-layer.sh" "$PWD" "$d/sar" bash "$d/fitted/build-with-layer.sh" "$PWD" "$d/fitted" bash "$d/triple/build-with-layer.sh" "$PWD" "$d/triple" bash "$d/vp9/build-with-layer.sh" "$PWD" "$d/vp9" bash "$d/touch/build-with-layer.sh" "$PWD" "$d/touch" bash "$d/algorithms/build-with-layer.sh" "$PWD" "$d/algorithms" bash "$d/spf/build-with-layer.sh" "$PWD" "$d/spf" bash "$d/usb/build-with-layer.sh" "$PWD" "$d/usb" bash "$d/eva/build-with-layer.sh" "$PWD" "$d/eva" bash "$d/waydroid/build-with-layer.sh" "${4:?missing Kbuild output directory}" "$@"
sha256sum -c --strict "$d/postimage.sha256"
