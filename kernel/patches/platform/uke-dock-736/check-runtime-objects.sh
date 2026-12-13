#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -x "$dir/dock-source" ]; then
    exec "$dir/dock-source" verify-runtime "$@"
fi
repo=$(git -C "$dir" rev-parse --show-toplevel)
make -s -C "$repo" build/host/dock-source
exec "$repo/build/host/dock-source" verify-runtime "$@"
