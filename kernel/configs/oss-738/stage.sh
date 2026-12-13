#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
cd "$(dirname "$0")"
sha256sum -c --strict SHA256SUMS
image=$(realpath -e -- "$1/boot/image")
mapper=$image/prepare-android-device-mapper.sh
parent=$image/prepare-android-device-mapper-axion.sh
echo "7fe7f456c0c8f917a746bc7cfe59c60cd02282e5638135a7cc15e8853f2eb126  $mapper" | sha256sum -c --strict
for dest in "$parent" "$image/controllers.config" "$image/inactive.config"; do
    [[ ! -e $dest && ! -L $dest ]]
done
install -m644 controllers.config inactive.config "$image/"
install -m755 "$mapper" "$parent"
install -m755 controllers.sh "$mapper"
