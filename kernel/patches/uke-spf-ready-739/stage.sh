#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Insert after the SSC algorithms in a private copy of the cumulative layer.
set -euo pipefail
src=$(dirname "$(realpath "$0")")
cd "${1:?Pass a copy of the cumulative layer directory}"
sha256sum --strict --quiet -c SHA256SUMS
(cd "$src"; sha256sum --strict --quiet -c SHA256SUMS)
test ! -e spf
test "$(grep -Fc 'bash "$d/algorithms/build-with-layer.sh" "$PWD" "$d/algorithms" ' apply.sh)" = 1
mkdir spf
install -m 644 "$src"/{SHA256SUMS,preimage.sha256,postimage.sha256,change.patch,fixture.c} spf/
install -m 755 "$src"/{check.sh,build-with-layer.sh} spf/
(cd spf; sha256sum --strict --quiet -c SHA256SUMS)
sed -i 's| "\$d/algorithms" | "$d/algorithms" bash "$d/spf/build-with-layer.sh" "$PWD" "$d/spf" |' apply.sh
grep -Fq '"$d/algorithms" bash "$d/spf/build-with-layer.sh" "$PWD" "$d/spf" ' apply.sh
bash -n apply.sh
{ awk '{print $2}' SHA256SUMS; echo spf/SHA256SUMS; } | LC_ALL=C sort -u | xargs sha256sum >SHA256SUMS.new
mv SHA256SUMS.new SHA256SUMS
sha256sum --strict --quiet -c SHA256SUMS
