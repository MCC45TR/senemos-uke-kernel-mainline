#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Exercise the real cumulative spec without building or installing the kernel.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]]
parent=$(realpath -e -- "$1")
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
include=$repo/packaging/rpm/kernel/include-active-devel.sh
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir first second reject
for d in first second;do
    bash "$include" "$parent" "$d" "$d/expanded.spec"
    sha=$(sha256sum <"$d/uke-kernel-devel.tar.xz" |cut -d' ' -f1)
    grep -Fq "$sha \"%{SOURCE614}\"" "$d/expanded.spec"
    awk '
        /with-axion[.]sh/ { layer=NR }
        /build-with-devel[.]sh/ { if (!layer || layer+1!=NR) exit 1; sdk=NR }
        /env UKE_CAMSS_MANAGER_REFERENCE=1 / { if (sdk+1!=NR) exit 1; found++ }
        END {if (found!=1) exit 1}
    ' "$d/expanded.spec"
done
diff -qr first second
tar -xJf first/uke-kernel-devel.tar.xz
diff -qr "$repo/packaging/rpm/kernel/devel" uke-kernel-devel
[[ $(wc -l <uke-kernel-devel/headers.sha256) == 8 ]]
refuse() {
    if bash "$include" "$1" reject reject/out.spec;then exit 1;fi
    [[ -z $(find reject -mindepth 1 -print -quit) ]]
}
refuse first/expanded.spec
for marker in 'Source614:' 'SOURCE614.*sha256sum' 'build-with-devel[.]sh' \
              'with-axion[.]sh' 'with-mipps[.]sh' 'oss_runtime_assets.*with-runtime' \
              'build-flicker-kernel-layer' 'env UKE_CAMSS_MANAGER_REFERENCE=1' 'uke-kernel-devel/check[.]sh';do
    sed "\\|$marker|d" "$parent" >bad.spec
    refuse bad.spec
    sed -n "p;\\|$marker|p" "$parent" >bad.spec
    refuse bad.spec
done
echo 'Verified reproducible kernel-devel export order and 19 rejected specs'
