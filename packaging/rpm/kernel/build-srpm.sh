#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
make -s -C "$repo" build/host/build-srpm build/host/check-source-layout build/host/normal-kernel-release
exec "$repo/build/host/build-srpm" "$repo" "$@"
