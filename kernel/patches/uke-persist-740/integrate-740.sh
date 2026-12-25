#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Extend a fresh private Source663 staging tree before the normal repack.
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
assets=$(realpath -e "$1")
test "$#" = 2
test "${assets##*/}" = uke-740
release=$2
[[ $release =~ ^7\.4\.0-[1-9][0-9]*-unstable$ ]]
test ! -e "$assets/persist"
test -f "$assets/eva/build-with-layer.sh"
(cd "$here"; sha256sum --strict --quiet -c SHA256SUMS)
cd "$assets"
for f in build-with-devel.sh verify-touch-740.sh; do
    test "$(grep -Fc "$release" "$f")" = 1
done
prefix='bash "$assets/eva/build-with-layer.sh" "$tree" "$assets/eva" '
next='bash "$tree/native-generated/uke-kernel-devel/build-with-devel.sh" "$@"'
test "$(grep -Fxc "$prefix$next" build-with-devel.sh)" = 1
mkdir persist
cp -p "$here"/{SHA256SUMS,README.md,build-with-layer.sh,change.patch,check-device.sh,pc-guest.sh,pc-test.c,postimage.sha256,preimage.sha256,integrate-740.sh} persist/
(cd persist; sha256sum --strict --quiet -c SHA256SUMS)
sed -i 's@^bash "\$assets/eva/build-with-layer.sh"@bash "$assets/persist/build-with-layer.sh" "$tree" "$assets/persist" bash "$assets/eva/build-with-layer.sh"@' build-with-devel.sh
grep -Fx 'bash "$assets/persist/build-with-layer.sh" "$tree" "$assets/persist" '"$prefix$next" build-with-devel.sh
bash -n build-with-devel.sh
