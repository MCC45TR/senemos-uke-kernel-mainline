#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Preserve the shared kernel's signed inventory. The standalone ramdisk
# must provide its own reboot-mode supplier, consumer and PMIC key parent.
set -Eeuo pipefail
[[ $# == 1 && ( $1 == shared || $1 == standalone ) ]] || exit 2
here=$(cd "$(dirname "$0")" && pwd)
base=$here/../../initramfs/android/uke-android17.modules
[[ $(wc -l <"$base") == 35 ]]
sed 's/\.zst$//' "$base"
if [[ $1 == standalone ]];then
    printf '%s\n' kernel/drivers/nvmem/nvmem_qcom-spmi-sdam.ko \
        kernel/drivers/power/reset/nvmem-reboot-mode.ko \
        kernel/drivers/power/reset/qcom-pon.ko
fi
