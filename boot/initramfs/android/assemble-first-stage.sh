#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
make -s -C "$repo" build/host/prepare-android-first-stage
exec "$repo/build/host/prepare-android-first-stage" --assemble "$@"
