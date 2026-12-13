#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

kernel_tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
shift 2
[[ $# -gt 0 ]]
patch=$assets/0001-block-efi-tag-fallback-warnings-with-disk.patch
(
    cd "$kernel_tree"
    sha256sum --check --strict --quiet "$assets/preimage.sha256"
    git apply --check "$patch"
    git apply "$patch"
    sha256sum --check --strict --quiet "$assets/postimage.sha256"
)
# The outer stable rebase restores block/partitions/efi.c after this command.
exec "$@"
