#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Use the exact UAPI from the kernel patch in both versions of the signed helper.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
here=$(cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
header=drivers/staging/android/uapi/ashmem.h
git -C "$work" apply --whitespace=error-all --include="$header" "$here/ashmem.patch"
awk -v path="$header" '$2==path' "$here/ashmem-android.sha256" |
    (cd "$work"; sha256sum --strict --quiet -c -)
base=boot/initramfs/android
proof=$(realpath -e -- "$1")
shared=$(realpath -e -- "$2")
[[ $proof != "$shared" ]]
check_source() {
    local root=$1 variant=$2 hash=$3
    printf '%s  %s\n' "$hash" "$root/$base/axion-boot-modules.cpp" | sha256sum -c --strict --quiet -
    for name in ashmem-uapi.h ashmem-client.h; do
        [[ ! -e $root/$base/$name && ! -L $root/$base/$name ]]
    done
    git -C "$root" apply --check --whitespace=error-all "$here/ashmem-$variant.patch"
}
check_source "$proof" proof beaec9a12d21d3ab5dccb4851304c23acf3a1a8c5e6d95f9403764c4e6a764b6
check_source "$shared" shared 4e81a3d1210c785cbb03d00700a50073a3e6d637c40656c4ce23070e921b3cd6
stage() {
    git -C "$1" apply --whitespace=error-all "$here/ashmem-$2.patch"
    install -m644 "$work/$header" "$1/$base/ashmem-uapi.h"
    install -m644 "$here/ashmem-client.h" "$1/$base/"
}
stage "$proof" proof
stage "$shared" shared
