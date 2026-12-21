#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(realpath "$1")/drivers/input/touchscreen/nt36532-uke
d=$(dirname "$(realpath "$0")")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
# Compare the applied driver against its pinned parent with the same inputs.
rel=drivers/input/touchscreen/nt36532-uke
mkdir -p "$rel"
cp "$src"/nt36532-uke-{matrix,protocol}.c "$rel/"
git apply -R --whitespace=error "$d/change.patch"
sha256sum --quiet -c "$d/preimage.sha256"
sed '/^#include/d' "$src"/nt36532-uke-{protocol,matrix}.h >driver.h
for version in original changed; do
    base=$rel
    if [[ $version == changed ]]; then base=$src; fi
    {
        echo '#include "driver.h"'
        sed -n '/^int nvt_uke_decode(/,/^}/p' "$base/nt36532-uke-protocol.c"
        sed '/^#include/d' "$base/nt36532-uke-matrix.c"
    } >"$version.c"
done
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -include "$d/fixture.c" -I. -DDRIVER)
cc=${HOSTCC:-gcc}
"$cc" "${flags[@]}" -Dnvt_uke_decode=parent_decode -Dnvt_uke_matrix_process=parent_process \
    -Dnvt_uke_matrix_reset=parent_reset -Dnvt_uke_matrix_set_wet_filter=parent_filter \
    -c original.c -o original.o
"$cc" "${flags[@]}" -c changed.c -o changed.o
"$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -I. "$d/fixture.c" original.o changed.o -o test
if [[ -n ${TEST_RUNNER:-} ]]; then "$TEST_RUNNER" ./test; else ./test; fi
