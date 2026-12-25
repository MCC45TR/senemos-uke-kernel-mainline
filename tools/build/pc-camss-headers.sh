#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Cross-check the independently authenticated source package before compilation.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
spec=$1
oss=$2/uke-oss-runtime-738.tar.xz
devel=$2/uke-kernel-devel.tar.xz
[[ -f $spec ]]
if ! grep -q '^Source655:' "$spec"; then
    [[ ! -e $oss ]]
    exit 0
fi
[[ -f $oss && -f $devel ]]
header=include/uapi/linux/qcom-camss-config.h
a=$(tar -xOJf "$oss" uke-oss-runtime-738/after.sha256 |awk -v p="$header" '$2==p {print $1}')
# Earlier releases did not modify the camera header in the runtime layer.
[[ -n $a ]] || exit 0
b=$(tar -xOJf "$devel" uke-kernel-devel/headers.sha256 |awk -v p="$header" '$2==p {print $1}')
if [[ ! $a =~ ^[0-9a-f]{64}$ || $b != "$a" ]] ||
    ! awk -v pin="$a" -v path="\"%{_uke_devel}/$header\"" '
        index($0,path) { if (!index($0, sprintf("%c%s%c %s | sha256sum --check --strict", 39, pin, 39, path))) exit 1; n++ }
        END { if (n!=1) exit 1 }' "$spec"; then
    echo "CAMSS header mismatch between Source655, Source614 and the package check" >&2
    exit 1
fi
echo "CAMSS header matches the runtime, external module SDK and spec"
