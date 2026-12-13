#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# -ge 3 ]]
root=$(realpath -e "$1")
assets=$(realpath -e "$2")
shift 2
(cd "$assets"; sha256sum --strict --quiet -c SHA256SUMS)
cd "$root"
d=drivers/gpu/drm/msm/dsi
for header in uke_panel{,_policy}.h; do
    [[ ! -e "$d/$header" && ! -L "$d/$header" ]]
done
tmp=$(mktemp -d)
trap 'rm -f "$tmp/test"; rmdir "$tmp"' EXIT
gcc -Wall -Wextra -Werror "$assets/test.c" -o "$tmp/test"
"$tmp/test"
git apply --check --whitespace=error "$assets/panel.patch" "$assets/owner.patch"
git apply --whitespace=error "$assets/panel.patch" "$assets/owner.patch"
restore() {
    local status=$?
    trap - EXIT
    git apply --reverse --whitespace=error "$assets/panel.patch" "$assets/owner.patch" || status=1
    rm -f "$d"/uke_panel{,_policy}.h "$tmp/test"
    rmdir "$tmp"
    exit "$status"
}
trap restore EXIT
install -m644 "$assets"/uke_panel{,_policy}.h "$d/"
"$@"
