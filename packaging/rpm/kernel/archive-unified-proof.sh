#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Archive the repository-owned inputs for the unified boot build checks.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]] || {
    echo "Usage: ${0##*/} SOURCE_COMMIT NEW_OUTPUT_TAR_XZ" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
source=$1
output=$(realpath -m -- "$2")
[[ $source =~ ^[0-9a-f]{40}$ && ! -e $output && ! -L $output ]]
[[ $(git -C "$repo" rev-parse --verify "$source^{commit}") == "$source" ]]
work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT

git -C "$repo" archive --format=tar "$source" \
    boot/image/provision/android-super.hpp \
    boot/image/build-unified-proof.sh \
    boot/image/link-unified-image.sh \
    boot/image/package-unified.sh \
    boot/image/package-systemd-shared.sh \
    boot/image/prepare-android-device-mapper.sh \
    boot/image/set-unified-kernel-cmdline.sh \
    boot/initramfs/android \
    boot/initramfs/build-unified-initramfs.sh \
    boot/initramfs/dracut/unified \
    boot/initramfs/make-initramfs-cpio.sh \
    boot/initramfs/uke-boot-dispatch.cpp \
    boot/initramfs/partition-readonly.h \
    boot/initramfs/unified-payload.cpp \
    boot/initramfs/unified-payload.h \
    kernel/patches/boot/uke-unified-bootargs-737 \
    kernel/patches/dm/android-default-key-737.patch \
    kernel/patches/fs/0001-fs-move-userspace-init-fs-on-pivot-root.patch \
    kernel/patches/fs/0002-fs-preserve-pid1-shared-filesystem-state.patch \
    packaging/rpm/kernel/check-unified-proof-spec.sh \
    packaging/rpm/kernel/with-unified-boot-proof.sh \
    tests/boot-dispatch/init-fixture.cpp \
    tools/build/inspect-embedded-initramfs.sh > "$work/source.tar"
printf '%s\n' "$source" > "$work/source-commit"
tar --append --file "$work/source.tar" --directory "$work" \
    --mtime=@0 --owner=0 --group=0 --numeric-owner source-commit
xz -9 -T1 -c "$work/source.tar" > "$work/source.tar.xz"
ln -- "$work/source.tar.xz" "$output"
