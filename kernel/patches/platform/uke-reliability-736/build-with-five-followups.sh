#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -x "$dir/with-patch-layer" ]; then
    exec "$dir/with-patch-layer" --profile reliability "$@"
fi
repo=$(git -C "$dir" rev-parse --show-toplevel)
make -s -C "$repo" build/host/with-patch-layer
exec "$repo/build/host/with-patch-layer" --profile reliability "$@"
