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
test ! -e io && test ! -L io
for f in build-with-devel.sh verify-touch-740.sh; do
    test "$(grep -Fc "$2" "$f")" = 1
done
(cd files; sha256sum --strict --quiet -c "$here/preimage.sha256")
entry='bash "$assets/persist/build-with-layer.sh" "$tree" "$assets/persist"'
test "$(grep -Fc "$entry" build-with-devel.sh)" = 1
mkdir io
cp -p "$here"/{SHA256SUMS,README.md,build-with-layer.sh,change.patch,check.sh,pc-camera.c,pc-rpc.c,preimage.sha256,postimage.sha256,integrate-740.sh} io/
(cd io; sha256sum --strict --quiet -c SHA256SUMS)
sed -i 's@bash "\$assets/persist/build-with-layer.sh"@bash "$assets/io/build-with-layer.sh" "$tree" "$assets/io" bash "$assets/persist/build-with-layer.sh"@' build-with-devel.sh
grep -Fq 'bash "$assets/io/build-with-layer.sh" "$tree" "$assets/io" '"$entry" build-with-devel.sh
bash -n build-with-devel.sh
