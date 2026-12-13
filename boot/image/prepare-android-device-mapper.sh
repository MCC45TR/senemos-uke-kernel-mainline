#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
make -s -C "$repo" build/host/configure-kernel-feature
if [ "$#" -eq 2 ] && [ "$1" = --project ]; then
    exec "$repo/build/host/configure-kernel-feature" project-dm "$2"
fi
exec "$repo/build/host/configure-kernel-feature" configure-dm "$@"
