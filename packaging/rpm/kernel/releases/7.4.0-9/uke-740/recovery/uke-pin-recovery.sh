#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run only on the packer's trusted output in a private build directory.
set -euo pipefail
export LC_ALL=C
[[ $# == 1 && -f $1 && ! -L $1 ]]
size=$(stat -c%s "$1")
(( size >= 4 && size <= 100*1024*1024-4096 ))
[[ $(od -An -tx1 -N4 "$1" |tr -d ' \n') == 28b52ffd ]]
zstd -qt -- "$1"
sum=$(sha256sum < "$1" | cut -d' ' -f1)
[[ $sum =~ ^[a-f0-9]{64}$ ]]
printf '/* SPDX-License-Identifier: GPL-2.0-only */\n'
printf '#define UKE_RECOVERY_BYTES %sU\n' "$size"
printf '#define UKE_RECOVERY_SHA256 { %s }\n' "$(sed -E 's/(..)/0x\1, /g;s/, $//' <<< "$sum")"
# Keep a readback copy for the host pairing check and recovery-status.
# Clang can otherwise fold the selector comparison into instructions.
printf '%s\n' 'static const u8 uke_recovery_image_pin[32] __initconst __used __retain = UKE_RECOVERY_SHA256;'
