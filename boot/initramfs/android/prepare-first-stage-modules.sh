#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
make -s -C "$repo" build/host/stage-boot-modules
mode=first-stage
if [ "${1:-}" = --wrapped-keys ]; then
    mode=first-stage-wrapped
    shift
fi
exec "$repo/build/host/stage-boot-modules" "$mode" "$@"
