#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run with a verified MI FC2 spec and its SOURCES directory.
set -Eeuo pipefail
[[ $# == 2 ]]
here=$(dirname "$(realpath -e "$0")")
spec=$(realpath -e "$1")
sources=$(realpath -e "$2")
check=$here/pc-typec-header.sh
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
touch legacy.spec
bash "$check" legacy.spec .
bash "$check" "$spec" "$sources" |grep -F 'USB-C header matches'
for input in uke-dock-journal-followups.tar.xz uke-mipps-738.tar.xz mi-fc2-driver-dispatch.patch; do
    cp "$sources/$input" .
done
mkdir uke-kernel-devel
printf '%064d  include/linux/power/uke-typec.h\n' 0 >uke-kernel-devel/headers.sha256
tar -cJf uke-kernel-devel.tar.xz uke-kernel-devel
if bash "$check" "$spec" . 2>errors; then exit 1; fi
grep -Fq 'differs from Source658 result' errors
if bash "$check" legacy.spec .; then exit 1; fi
