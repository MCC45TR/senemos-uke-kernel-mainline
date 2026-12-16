#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Only use the private test layout. No host APKs, storage, or network.
set -Eeuo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
exec timeout -k 2 12 bwrap --unshare-all --die-with-parent --clearenv \
    --ro-bind "$here/qemu-aarch64-static" /qemu --ro-bind "$here/apex" /apex \
    --ro-bind "$here/probe" /test --ro-bind "$here/libuke_frames.so" /system/lib64/libuke_frames.so \
    --dev /dev --proc /proc --tmpfs /tmp -- /qemu \
    -E LD_LIBRARY_PATH=/apex/com.android.runtime/lib64/bionic:/system/lib64 /test "$@"
