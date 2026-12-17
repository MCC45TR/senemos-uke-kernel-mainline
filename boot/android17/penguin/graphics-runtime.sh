#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect the installed ARM64 minigbm dependencies in PRODUCT_OUT.
# Emit only the additional files needed alongside graphics.sha256.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]] || { echo "Usage: $0 PRODUCT_OUT" >&2;exit 2; }
cd "$1"
fail() { echo "PenguinOS graphics: $*" >&2;exit 1; }
allocator=vendor/bin/hw/android.hardware.graphics.allocator-service.minigbm
mapper=vendor/lib64/hw/mapper.minigbm.so
libs=(libminigbm_gralloc libminigbm_gralloc4_utils android.hardware.graphics.allocator-V{2,3}-ndk
      android.hardware.graphics.mapper@4.0 libgralloctypes libdmabufheap libdrm libhardware libui)
files=(vendor/etc/init/allocator.rc vendor/etc/vintf/manifest/{allocator,mapper.minigbm}.xml)
for lib in "${libs[@]}";do
    path=vendor/lib64/$lib.so
    [[ -s $path && ! -L $path ]] || fail "Missing $path"
    readelf -hW "$path" | grep -E 'Machine: +AArch64$' >/dev/null || fail "Not AArch64: $path"
    readelf -dW "$path" | grep -F "(SONAME)" | grep -F "[$lib.so]" >/dev/null || fail "Wrong SONAME in $path"
    files+=("$path")
done
for path in "${files[@]:0:3}";do
    [[ -s $path && ! -L $path ]] || fail "Missing $path"
done
sha256sum --strict --quiet -c - <<'SUM' || fail 'Unexpected minigbm service'
6399fd2e6ab2b4297a64eac9d3593d9c4dd9c0cfd12094ac75f3858f1ff7ad4e  vendor/etc/init/allocator.rc
SUM
# assemble_vintf emits schema 9 with fqnames for the installed pair.
# Source fixtures use schema 1 with interface elements. Reject mixed sets.
if grep -Fxq '<manifest version="9.0" type="device">' "${files[1]}";then
    sha256sum --strict --quiet -c - <<'SUM' || fail 'Unexpected installed minigbm declarations'
7f2924173b7b9a4ec765986032fda70c67dba08bc1b1241505be2aaa3f20454a  vendor/etc/vintf/manifest/allocator.xml
89ea599e25d05f4316d88982b4ea9aa817add552da1817895d5e104e3a33d4c6  vendor/etc/vintf/manifest/mapper.minigbm.xml
SUM
else
    sha256sum --strict --quiet -c - <<'SUM' || fail 'Unexpected source minigbm declarations'
84c750101c40305411b6ef10fc608352e7751972b51f2273a37f172f2e5ee160  vendor/etc/vintf/manifest/allocator.xml
f0ac3ccce6dc2c0e9e129cad271c92192f7e19d8b3efa7c8f88e2eb80574819f  vendor/etc/vintf/manifest/mapper.minigbm.xml
SUM
fi
needs() {
    readelf -dW "$1" | grep -F '(NEEDED)' | grep -F "[$2.so]" >/dev/null || fail "Missing $2 dependency in $1"
}
needs "$allocator" android.hardware.graphics.allocator-V3-ndk
needs "$allocator" libminigbm_gralloc4_utils
needs "$mapper" android.hardware.graphics.allocator-V2-ndk
for file in "$allocator" "$mapper" vendor/lib64/hw/gralloc.minigbm.so;do needs "$file" libminigbm_gralloc;done
strings -a -n3 vendor/lib64/libminigbm_gralloc.so | grep -Fx msm >/dev/null || fail 'No MSM driver name in minigbm'
# A matching SONAME alone does not ensure the C++ DMA heap ABI.
# Resolve every BufferAllocator symbol actually used by this build.
imports=$(nm -D -u vendor/lib64/libminigbm_gralloc.so |
    awk '$1=="U" && $2~/BufferAllocator/ {sub(/@.*/,"",$2);print $2}' | sort -u)
exports=$(nm -D --defined-only vendor/lib64/libdmabufheap.so |
    awk 'NF==3 {sub(/@.*/,"",$3);print $3}' | sort -u)
if [[ -n $imports ]];then
    missing=$(comm -23 <(printf '%s\n' "$imports") <(printf '%s\n' "$exports"))
    [[ -z $missing ]] || fail "Unresolved DMA heap symbols $missing"
fi
sha256sum "${files[@]}"
