#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
make -s -C "$repo" build/host/stage-boot-modules
exec "$repo/build/host/stage-boot-modules" first-stage "$@"
