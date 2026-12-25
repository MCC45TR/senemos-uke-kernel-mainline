#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Inputs are the full patched source tree and the existing kernel RPM SOURCES.
set -euo pipefail
ulimit -c 0
here=$(dirname "$(realpath -e "$0")")
kernel=$(realpath -e "$1")
assets=$(realpath -e "$2")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
(cd "$assets"; sha256sum --strict -c "$here/fixtures.sha256")
bash "$here/check-lifecycle.sh" "$kernel"
for name in io gem; do
    layer="$here/../uke-$name-740"
    (cd "$kernel"; sha256sum --strict -c "$layer/postimage.sha256")
    bash "$layer/check.sh" "$kernel"
done
cd "$tmp"
tar -xJf "$assets/uke-fastrpc-controllers-738.tar.xz" uke-fastrpc-ready-738
(cd uke-fastrpc-ready-738; git apply --whitespace=error "$here/fixture.patch"; bash test-ready.sh "$kernel")
tar -xJf "$assets/uke-oss-runtime-738.tar.xz" uke-oss-runtime-738/gem.{h,inc} uke-oss-runtime-738/gem-summary.c
cd uke-oss-runtime-738
src=$kernel/drivers/gpu/drm/msm
{
    cat gem.h
    echo '#define drm_WARN_ON_ONCE(dev, cond) (cond)'
    echo '#define drm_gem_is_imported(obj) false'
    sed -n '/^static int sync_for_device(/,/^}/p; /^static void sync_for_cpu(/,/^}/p; /^static struct page \*\*get_pages(/,/^}/p; /^static void put_pages(/,/^}/p' "$src/msm_gem.c"
    cat gem.inc
} > lifecycle.c
sed 's/\bpages\b/sgt/g' gem-summary.c > summary.c
{
    sed -n '/^static inline bool is_resident(/,/^}/p' "$src/msm_gem.h"
    sed -n '/^static int msm_gem_summary_show(/,/^}/p' "$src/msm_debugfs.c"
} > summary-under-test.h
for test in lifecycle summary; do
    "${CC:-gcc}" -O2 -Wall -Werror -std=gnu11 -UNDEBUG -fsanitize=undefined \
        -fno-sanitize-recover=all "$test.c" -o "$test"
    "./$test"
done
