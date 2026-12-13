#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../../../.." && pwd)
make -s -C "$repo" build/host/make-initramfs-cpio build/host/prepare-fedora build/host/stage-boot-modules build/host/stage-rescue-runtime build/host/build-fedora-payload
exec "$repo/build/host/build-fedora-payload" "$here" "$@"
