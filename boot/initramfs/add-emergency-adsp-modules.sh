#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copy the actual kernel release's dependency closure into the initramfs.
set -Eeuo pipefail
[[ $# -ge 3 ]]
stage=$1 release=$2 target=$3
shift 3
source_modules=$stage/lib/modules/$release
for driver in qcom_q6v5_pas vfat "$@"; do
    dependencies=$(modprobe -C /dev/null -d "$stage" -S "$release" --show-depends "$driver")
    while read -r action path extra; do
        case $action in
            builtin) continue;;
            insmod)
                [[ -z $extra && $path == "$source_modules/kernel/"* &&
                   ${path#"$source_modules/kernel/"} =~ ^[a-zA-Z0-9_/.-]+[.]ko[.]zst$ &&
                   ${path#"$source_modules/kernel/"} != *..* ]]
                install -Dm644 "$path" "$target/${path#"$source_modules/"}";;
            *) exit 1;;
        esac
    done <<< "$dependencies"
done
[[ -s $target/kernel/drivers/remoteproc/qcom_q6v5_pas.ko.zst ]]
