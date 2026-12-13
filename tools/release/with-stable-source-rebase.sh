#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/with-stable-source-rebase
exec "$repo/build/host/with-stable-source-rebase" "$@"
