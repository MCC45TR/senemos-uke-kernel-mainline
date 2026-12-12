#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage the source layer once, before the common kernel and provisioning links.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
image=$(realpath -e -- "$1/boot/image")
shared=$(realpath -e -- "$2")
boot=$shared/boot/initramfs
(cd "$here"; sha256sum -c --strict --quiet SHA256SUMS)
[[ ! -e "$image/prepare-android-device-mapper-base.sh" && ! -e "$boot/axion-runtime.h" ]]
bash "$here/stage-memory-client.sh" "$1" "$shared"
git -C "$1" apply --check --whitespace=error-all "$here/proof-shared-cmdline.patch"
git -C "$1" apply --whitespace=error-all "$here/proof-shared-cmdline.patch"
git -C "$shared" apply --check --whitespace=error-all "$here/shared.patch"
git -C "$shared" apply --whitespace=error-all "$here/shared.patch"
git -C "$shared" apply --check --whitespace=error-all "$here/shared-release-child.patch"
git -C "$shared" apply --whitespace=error-all "$here/shared-release-child.patch"
git -C "$shared" apply --check --whitespace=error-all "$here/services.patch"
git -C "$shared" apply --whitespace=error-all "$here/services.patch"
install -m644 "$here/axion-runtime.h" "$boot/"
install -m644 "$here/axion-uke-20261208-gms.json" "$here/select-profile.sh" "$boot/android/"
mv -- "$image/prepare-android-device-mapper.sh" "$image/prepare-android-device-mapper-base.sh"
install -m644 "$here/axion.config" "$image/"
install -m755 "$here/axion-config.sh" "$image/prepare-android-device-mapper.sh"
