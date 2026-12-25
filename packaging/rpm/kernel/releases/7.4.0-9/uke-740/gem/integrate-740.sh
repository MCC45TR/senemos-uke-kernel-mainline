#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run against a private Source663 staging directory before packing it.
set -euo pipefail
[[ $# == 2 && $2 =~ ^7\.4\.0-[1-9][0-9]*-unstable$ ]]
here=$(dirname "$(realpath -e "$0")")
assets=$(realpath -e "$1")
test "${assets##*/}" = uke-740
(cd "$here"; sha256sum --strict --quiet -c SHA256SUMS)
cd "$assets"
test ! -e gem && test ! -L gem
for f in build-with-devel.sh verify-touch-740.sh; do
    test "$(grep -Fc "$2" "$f")" = 1
done
(cd files; sha256sum --strict --quiet -c "$here/preimage.sha256")
entry='bash "$assets/io/build-with-layer.sh" "$tree" "$assets/io"'
test "$(grep -Fc "$entry" build-with-devel.sh)" = 1
mkdir gem
cp -p "$here"/{SHA256SUMS,README.md,build-with-layer.sh,change.patch,check.sh,pc-gem.c,preimage.sha256,postimage.sha256,integrate-740.sh} gem/
(cd gem; sha256sum --strict --quiet -c SHA256SUMS)
sed -i 's@bash "\$assets/io/build-with-layer.sh"@bash "$assets/gem/build-with-layer.sh" "$tree" "$assets/gem" bash "$assets/io/build-with-layer.sh"@' build-with-devel.sh
grep -Fq 'bash "$assets/gem/build-with-layer.sh" "$tree" "$assets/gem" '"$entry" build-with-devel.sh
bash -n build-with-devel.sh
