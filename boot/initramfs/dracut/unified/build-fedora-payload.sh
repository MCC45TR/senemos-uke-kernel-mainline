#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail

[[ $# == 4 || $# == 9 || ( ( $# == 10 || $# == 13 ) && ${10} == --axion-rescue ) ]] || {
    echo "Usage: ${0##*/} STAGED_FEDORA_ROOT GEN_INIT_CPIO OUTPUT_GZIP EPOCH [KERNEL_TREE MODULE_ROOT INVENTORY CERTIFICATE RELEASE [--axion-rescue [INPUT_DIR INVENTORY_SHA256 KERNEL_SOURCE_COMMIT]]]" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")" && pwd)
source_root=$(realpath -e -- "$1")
output=$(realpath -m -- "$3")
[[ -d $source_root && $source_root != / && $output != "$source_root/"* ]]
[[ ! -e $output && ! -L $output ]]

work=$(mktemp -d "${output}.fedora.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp -a --reflink=auto -- "$source_root/." "$work"
bash "$here/prepare-fedora.sh" "$work"
if [[ $# == 13 ]]; then
    bash "$here/stage-rescue-runtime.sh" "$work" "${11}" "${12}" "$9" "${13}"
fi
if [[ $# -ge 10 ]]; then
    bash "$here/stage-rescue-modules.sh" "$work" "${@:5:6}"
elif [[ $# == 9 ]]; then
    bash "$here/stage-rescue-modules.sh" "$work" "${@:5}"
fi
bash "$here/../../make-initramfs-cpio.sh" "$work" "$2" "$output" "$4"
