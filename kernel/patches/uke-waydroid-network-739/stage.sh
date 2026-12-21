#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Prepare a private copy of the production layer for the next cumulative SRPM.
set -euo pipefail
src=$(dirname "$(realpath "$0")")
cd "${1:?Pass a copy of the cumulative layer directory}"
sha256sum --strict --quiet -c SHA256SUMS
test ! -e waydroid
test "$(grep -Fc ' "$@"' apply.sh)" = 1
mkdir waydroid
install -m 644 "$src/../../configs/profiles/waydroid-network.config" waydroid/
install -m 644 "$src"/{netd-before.config,netd-after.config,resolved-network.sh} waydroid/
install -m 755 "$src/build-with-layer.sh" "$src/../../tests/check-waydroid-network.sh" waydroid/
(cd waydroid && sha256sum netd-before.config netd-after.config resolved-network.sh build-with-layer.sh check-waydroid-network.sh waydroid-network.config > SHA256SUMS)
sed -i 's| "\$@"$| bash "$d/waydroid/build-with-layer.sh" "${4:?missing Kbuild output directory}" "$@"|' apply.sh
grep -Fq '"$d/waydroid/build-with-layer.sh"' apply.sh
sed -i '/^bash .*waydroid\/build-with-layer/i [[ $1 == bash && $2 == */build-with-devel.sh ]] || exit 1' apply.sh
{ awk '{print $2}' SHA256SUMS; echo waydroid/SHA256SUMS; } | LC_ALL=C sort -u | xargs sha256sum > SHA256SUMS.new
mv SHA256SUMS.new SHA256SUMS
sha256sum --strict --quiet -c SHA256SUMS
