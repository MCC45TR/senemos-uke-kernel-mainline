#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -x "$dir/source-fixture" ]; then
    exec "$dir/source-fixture" exposure-timing "$dir" "$@"
fi
repo=$(git -C "$dir" rev-parse --show-toplevel)
make -s -C "$repo" build/host/source-fixture
exec "$repo/build/host/source-fixture" exposure-timing "$dir" "$@"
