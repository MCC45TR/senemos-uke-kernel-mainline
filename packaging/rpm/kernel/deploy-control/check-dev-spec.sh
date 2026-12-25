#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the original split, including the context inserted by the reviewed
# 7.3.8 devel wrapper, compression settings and compatibility provides.
set -Eeuo pipefail
[[ $# == 1 && -s $1 ]]
here=$(dirname "$(realpath -e "$0")")
dir=$(mktemp -d)
trap 'rm -f -- "$dir/kernel.spec" "$dir/dev.patch"; rmdir "$dir"' EXIT
cp "$1" "$dir/kernel.spec"
cd "$dir"
# shellcheck disable=SC2016
sed -e 's/^+%global _binary_payload w5T4[.]zstdio$/+%global _binary_payload w5T32.zstdio/' \
    -e '/^ %package core$/a\ Provides: senemos-uke-linux-kernel-mainline-unstable-core = %{version}-%{release}' \
    -e '/^ %package devel$/a\ Provides: senemos-uke-linux-kernel-mainline-unstable-devel = %{version}-%{release}' \
    -e '/with-axion[.]sh"/a\         bash "$uke_devel_assets/build-with-devel.sh" "$PWD" %{_uke_out} '\''%{krel}'\'' %{_uke_devel} \\' \
    "$here/split.patch" >dev.patch
git apply --no-index --recount --reverse --check dev.patch
