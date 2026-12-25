#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Pair the production module tree with the approved ARM64 Recovery runtime.
set -euo pipefail
umask 077
export LC_ALL=C
[[ $# == 3 ]]
layer=$(dirname "$(realpath -e "$0")")
tree=$(realpath -e "$2")
out=$(realpath -e "$3")
pair=$out/uke-recovery-pair
(cd "$layer"; sha256sum --strict --quiet -c SHA256SUMS)
case "$1" in
    prepare)
        work=$(mktemp -d "$out/.recovery-sdk.XXXXXXXX")
        trap 'find "$work" -depth -delete' EXIT
        tar -C "$work" --zstd --no-same-owner -xf "$layer/runtime.tar.zst"
        sdk=$work/sdk
        export SENEMOS_ARM64_ROOT=$sdk CRYPTSETUP_ARM64=$sdk/bin/cryptsetup
        rustc --edition=2021 -Dwarnings -O "$layer/carrier.rs" -o "$work/carrier"
        "$layer/standalone-pair.sh" prepare "$tree" "$out" "$pair" \
            "$sdk/init" "$(<"$layer/app.sha256")" "$sdk/font.ttf" "$sdk/lib/firmware" \
            "$layer/uke-pin-recovery.sh" "$work/carrier" "$layer/header-a" "$layer/header-b"
        install -m644 "$pair/uke-recovery-pin.h" "$tree/init/uke-recovery-pin.h"
        ;;
    verify)
        cmp "$layer/app.sha256" "$pair/application.sha256"
        "$layer/standalone-pair.sh" verify "$tree" "$out" "$pair" "$layer/uke-pin-recovery.sh"
        "$layer/check-pair.sh" "$out/arch/arm64/boot/Image" "$pair/recovery-v4.unsigned"
        ;;
    *) exit 2 ;;
esac
