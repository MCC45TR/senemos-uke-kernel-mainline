#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply the unified bootarg path to the staged ARM64 ABL selector.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
assets=$(cd -- "$(dirname -- "$0")" && pwd)
tree=$(realpath -e -- "$1")
shift
[[ -d $tree && $tree != / ]]
path=$tree/arch/arm64/kernel
selector=$path/uke-root-selector.h
unified=$path/uke-unified-bootargs.h
[[ -f $selector && ! -L $selector && ! -e $unified && ! -L $unified ]]
(cd -- "$assets"; sha256sum -c --strict --quiet SHA256SUMS)
printf '%s  %s\n' c9d89868ba59eb70d042bbb3f70f8c036a3b45004e9f82c2a2accd1bb7cde94d "$selector" |
    sha256sum -c --strict --quiet

work=$(mktemp -d "$path/.uke-unified.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp -p -- "$selector" "$work/legacy.h"
patch -s -o "$work/selector.h" "$selector" "$assets/root-selector.patch"
printf '%s  %s\n' ff3c987f86455ba58363b40a3e9ad144f0689044dca889ebae811d25f67518be "$work/selector.h" |
    sha256sum -c --strict --quiet

restore() {
    local status=$?
    trap - EXIT
    if mv -T -- "$work/legacy.h" "$selector" && rm -f -- "$unified"; then
        find "$work" -depth -delete
    else
        printf 'Unified bootarg source restoration requires %s\n' "$work" >&2
        status=44
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
install -m644 "$assets/uke-unified-bootargs.h" "$unified"
chmod --reference="$selector" "$work/selector.h"
mv -T -- "$work/selector.h" "$selector"
"$@"
printf '%s  %s\n' ff3c987f86455ba58363b40a3e9ad144f0689044dca889ebae811d25f67518be "$selector" |
    sha256sum -c --strict --quiet
cmp -- "$assets/uke-unified-bootargs.h" "$unified"
