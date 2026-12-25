#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Historical views require the older set of disabled symbols in the NFC
# comparison. Check the upstream transition and every enabled setting.
set -euo pipefail
export LC_ALL=C
here=$(dirname "$(realpath "$0")")
cfg=${UKE_VI_LEGACY_CONFIG:?}
[[ $cfg == "$PWD/native-generated/normal-vi-linked/legacy-config/.config" ]]
node "$here/project740.mjs" "$cfg" "$PWD"/native-generated/migration-manager-{before-,}{native,cdsp,waydroid}/.config
prev=$(mktemp -d "$PWD/native-generated/historical.XXXXXXXX")
trap 'find "$prev" -depth -delete' EXIT
cp "$cfg" "$prev/.config"
make -s -C "$PWD" O="$prev" ARCH=arm64 LLVM=1 LLVM_IAS=1 olddefconfig
diff -u <(grep '^CONFIG_' "$cfg"|sort) <(grep '^CONFIG_' "$prev/.config"|sort)
cp "$prev/.config" "$cfg"
bash "$@"
