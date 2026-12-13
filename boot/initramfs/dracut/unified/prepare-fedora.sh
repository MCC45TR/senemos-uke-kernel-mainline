#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../../../.." && pwd)
make -s -C "$repo" build/host/prepare-fedora
exec "$repo/build/host/prepare-fedora" "$here" "$@"
