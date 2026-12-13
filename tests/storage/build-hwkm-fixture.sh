#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Called in the private VM staging directory of pc-storage-arm64.sh.
set -euo pipefail
repo=$(realpath "$1")
ar=$2
cp -L "$ar/usr/lib64/libstdc++.so.6" root/usr/lib64/
clang++ --target=aarch64-redhat-linux --sysroot="$ar" -fuse-ld=lld -Wall -Wextra -Werror -std=c++20 \
    --gcc-install-dir="$ar/usr/lib/gcc/aarch64-redhat-linux/16" -L"$ar/usr/lib64" -Wl,-rpath-link,"$ar/usr/lib64" \
    -I"$repo/kernel/patches/uke-hwkm-luks-738" "$repo/boot/initramfs/hwkm-luks/hwkm-luks.cpp" \
    "$repo/tests/storage/hwkm-fixture.cpp" -l:libcryptsetup.so.12 -l:libdevmapper.so.1.02 -lcrypto -o root/sbin/hwkm-test
