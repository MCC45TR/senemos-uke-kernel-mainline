#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Fingerprint the exact applied Linux tree before the producer unwinds its overlays.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 1 ]] || {
    echo "Usage: ${0##*/} PREPARED_LINUX_TREE" >&2
    exit 2
}
tree=$(realpath -e -- "$1")
[[ $tree != / && -f $tree/Makefile && -f $tree/scripts/config ]]
tar -C "$tree" --sort=name --format=gnu --mtime=@0 --owner=0 --group=0 --numeric-owner \
    --exclude='./.git' -cf - . | sha256sum | cut -d ' ' -f 1
