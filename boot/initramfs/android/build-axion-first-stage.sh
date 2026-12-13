#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../../.." && pwd)
make -s -C "$repo" build/host/prepare-android-first-stage build/host/stage-boot-modules
exec "$repo/build/host/prepare-android-first-stage" --axion "$here/axion-uke-20261123.json" "$@"
