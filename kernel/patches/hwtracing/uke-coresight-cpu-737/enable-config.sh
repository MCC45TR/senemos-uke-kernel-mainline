#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -f "$here/configure-kernel-feature.rs" ]; then
    work=$(mktemp -d)
    trap 'unlink "$work/configure-kernel-feature" 2>/dev/null || :; rmdir -- "$work"' EXIT
    "${RUSTC:-rustc}" --edition=2021 -D warnings "$here/configure-kernel-feature.rs" -o "$work/configure-kernel-feature"
    "$work/configure-kernel-feature" configure-coresight "$@"
    exit
fi
repo=$(CDPATH= cd -- "$here/../../../.." && pwd)
make -s -C "$repo" build/host/configure-kernel-feature
exec "$repo/build/host/configure-kernel-feature" configure-coresight "$@"
