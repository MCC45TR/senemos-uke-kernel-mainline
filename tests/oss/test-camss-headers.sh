#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Use a cumulative source spec with an ordered devel wrapper and Source655.
set -Eeuo pipefail
[[ $# == 2 ]]
spec=$(realpath -e "$1")
runtime=$(realpath -e "$2")
repo=$(cd "$(dirname "$0")"/../.. && pwd -P)
check=$repo/tools/build/pc-camss-headers.sh
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir first second
for d in first second; do
    ln -s "$runtime" "$d/uke-oss-runtime-738.tar.xz"
    bash "$repo/packaging/rpm/kernel/include-active-devel.sh" --refresh "$spec" "$d" "$d/new.spec"
    bash "$check" "$d/new.spec" "$d"
done
diff -qr first second
reject() {
    if bash "$check" "$1" first 2>/dev/null; then exit 1; fi
}
line='/qcom-camss-config[.]h/'
sed "${line}d" first/new.spec >bad
reject bad
sed "${line}p" first/new.spec >bad
reject bad
sed -E "${line}s/[a-f0-9]{64}/bad/" first/new.spec >bad
reject bad
tar -xJf first/uke-kernel-devel.tar.xz
sed -Ei "${line}s/[a-f0-9]{64}/bad/" uke-kernel-devel/headers.sha256
tar -cJf first/uke-kernel-devel.tar.xz uke-kernel-devel
reject first/new.spec
echo 'Verified both UAPI checks and rejected four inconsistent package inputs'
