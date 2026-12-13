#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/package-unified build/host/inspect-embedded-initramfs
exec "$repo/build/host/package-unified" "$repo" "$@"
