#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -eq 1 || ( $# -eq 2 && $2 == --syntax-only ) ]]
tree=$(realpath -e -- "$1")
src=$tree/drivers/gpu/drm/msm/msm_gem.c
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
{
    awk '/^#define MSM_BO_(SCANOUT|GPU_READONLY|NO_SHARE|WC|CACHED|UNCACHED|CACHED_COHERENT) / {print;n++}
         END{if(n!=7)exit 1}' "$tree/include/uapi/drm/msm_drm.h"
    awk '/^#define SZ_(2|16|32|128)M[[:space:]]/ {print;n++}
         END{if(n!=4)exit 1}' "$tree/include/linux/sizes.h"
    cat "$assets/fixture.h"
    awk '/^static bool uke_gem_(large|wc)_folios = true;$/ {print;vars++}
         /^static struct vfsmount \*msm_gem_backing_mount\(/ {keep=1;begin++}
         keep {print}
         keep && /^}/ {keep=0;closed++}
         END{if(begin!=1 || closed!=1 || vars!=2)exit 1}' "$src"
    cat "$assets/tests.inc"
} >"$tmp/check.c"
flags=(-std=c11 -O2 -Wall -Wextra -Werror -UNDEBUG)
if [[ ${2:-} == --syntax-only ]];then
    "${CC:-cc}" "${flags[@]}" -fsyntax-only "$tmp/check.c"
else
    "${CC:-cc}" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$tmp/check.c" -o "$tmp/check"
    "$tmp/check"
fi
