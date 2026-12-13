#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Keep the standalone producer on the verified normal kernel patch set.
set -Eeuo pipefail
export LC_ALL=C

[[ $# -ge 4 ]] || {
    echo "Usage: ${0##*/} NORMAL_BOOT_CAPSULE RESCUE_SOURCE_CAPSULE KERNEL_TREE PRODUCER [ARGS...]" >&2
    exit 2
}
normal=$(realpath -e -- "$1")
rescue=$(realpath -e -- "$2")
tree=$(realpath -e -- "$3")
shift 3
for patch in \
    kernel/patches/dm/android-default-key-737.patch \
    kernel/patches/fs/0001-fs-move-userspace-init-fs-on-pivot-root.patch \
    kernel/patches/fs/0002-fs-preserve-pid1-shared-filesystem-state.patch; do
    cmp -- "$normal/$patch" "$rescue/$patch"
done
bash "$rescue/packaging/rpm/kernel/with-unified-boot-proof.sh" \
    "$tree/boot-recipe/src/boot/build-payload.sh" "$tree" --with-applied-source "$@"
