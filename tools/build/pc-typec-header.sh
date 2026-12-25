#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Replay only the exported header, using verified SRPM inputs, before Kbuild.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -f $1 ]]
sources=$(realpath -e "$2")
if ! grep -Fxq 'Source658: mi-fc2-driver-dispatch.patch' "$1"; then
    [[ ! -e $sources/mi-fc2-driver-dispatch.patch ]]
    exit 0
fi
header=include/linux/power/uke-typec.h
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
export GIT_CEILING_DIRECTORIES=$(dirname "$scratch")
cd "$scratch"
tar -xOJf "$sources/uke-dock-journal-followups.tar.xz" ./patches/01-cc.patch |
    git apply --include="$header" -
tar -xOJf "$sources/uke-mipps-738.tar.xz" uke-mipps-738/mipps.patch |
    git apply --include="$header" -
git apply --include="$header" "$sources/mi-fc2-driver-dispatch.patch"
[[ -f $header && ! -L $header ]]
expected=$(tar -xOJf "$sources/uke-kernel-devel.tar.xz" uke-kernel-devel/headers.sha256 |
    awk -v path="$header" '$2==path {print $1}')
actual=$(sha256sum <"$header" |cut -d' ' -f1)
if [[ $actual != "$expected" ]]; then
    echo "Source614 $header digest '$expected' differs from Source658 result $actual" >&2
    exit 1
fi
echo "USB-C header matches the kernel-devel manifest after MI FC2"
