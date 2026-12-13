#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/check-source-layout
exec "$repo/build/host/check-source-layout" "$repo" "$@"
