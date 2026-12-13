#!/usr/bin/bash
set -Eeuo pipefail
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
kernel=$(realpath -e "${1:?prepared kernel source tree}")
base=0001-uke-wire-o82-ambient-color-through-drm-and-iio.patch
neutral=follow-up/0002-o82-skip-neutral-drm-transaction.patch
profiles=follow-up/0003-o82-expose-srgb-and-display-p3-factory-icc.patch
p3_edid=follow-up/0004-drm-msm-publish-builtin-o82-p3-edid.patch
case ${2:-} in
    '') patches=("$base" "$neutral" "$profiles" "$p3_edid"); options=() ;;
    --reverse) patches=("$p3_edid" "$profiles" "$neutral" "$base"); options=(--reverse) ;;
    *) exit 2 ;;
esac
for patch in "${patches[@]}"; do
    git -C "$kernel" apply --check --whitespace=error "${options[@]}" "$assets/$patch"
    git -C "$kernel" apply --whitespace=error "${options[@]}" "$assets/$patch"
done
