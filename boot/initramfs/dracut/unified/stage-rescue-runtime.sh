#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../../../.." && pwd)
make -s -C "$repo" build/host/stage-rescue-runtime
exec "$repo/build/host/stage-rescue-runtime" "$@"
