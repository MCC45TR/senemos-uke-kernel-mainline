#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/set-unified-kernel-cmdline build/host/link-unified-image
exec "$repo/build/host/link-unified-image" "$@"
