#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/set-unified-kernel-cmdline
exec "$repo/build/host/set-unified-kernel-cmdline" "$@"
