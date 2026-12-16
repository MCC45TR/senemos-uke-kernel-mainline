#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Use the vendor-package-ver.sh pin from AOSP dragonboard android-17.0.0_r2.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 ]] || { echo "Usage: ${0##*/} LINARO_TGZ TURNIP_USR_SHARE NEW_DIRECTORY" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd)
archive=$(realpath -e -- "$1")
share=$(realpath -e -- "$2")
out=$(realpath -m -- "$3")
[[ -f $archive && -d $share && ! -e $3 && ! -L $3 && ! -e $out ]] || exit 1
pin=f8624268bf5f10d9665a20e241513c48aa6675f093f9251cef9a90051f7f940579e99ae5f61bbc1a795eada117f576f0cec4ed391ff20dee6fd49f89356748ea
[[ $(sha512sum < "$archive") == "$pin  -" ]] || { echo 'Unexpected Linaro archive' >&2; exit 1; }
tmp=$(mktemp -d -- "$(dirname -- "$out")/.uke-mesa.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
prefix=vendor/linaro/shared/20250929/mesa_prebuilt
# The pinned self-extractor has a 23-line shell header. Never execute it.
tar -xzOf "$archive" extract-linaro_devices-20250929.sh | tail -n +24 |
    tar -xzf - --no-same-owner --no-same-permissions -C "$tmp" -- \
        "$prefix/LICENSE" "$prefix/lib64/libgallium_dri.so" \
        "$prefix"/lib64/egl/{libEGL_mesa,libGLESv1_CM_mesa,libGLESv2_mesa}.so

cd "$tmp/$prefix"
install -Dm644 "$share/uke-gbos-turnip-android/libvulkan_freedreno.so" lib64/hw/vulkan.freedreno.so
install -Dm644 -t turnip "$share"/licenses/uke-gbos-turnip-android/{LICENSE,NOTICE,LIBDRM-LICENSE,license.rst}
sha256sum --strict -c "$here/mesa.sha256"

# Android uses suffixes for discovery. The four loader-facing files carry
# different SONAMEs. Verify these and their complete NEEDED sets before Soong.
check_elf() {
    local lib=$1 soname=$2
    shift 2
    readelf -hW "$lib" | grep -Eq 'Machine: +AArch64$'
    readelf -lW "$lib" | awk '$1=="LOAD" {n++; if ($NF!="0x4000") exit 1} END{if (!n) exit 1}'
    local dynamic
    dynamic=$(readelf -dW "$lib")
    [[ $(awk '/\(SONAME\)/ {print $5}' <<< "$dynamic") == "[$soname]" ]]
    diff -u <(printf '[%s.so]\n' "$@" | sort) \
        <(awk '/\(NEEDED\)/ {print $5}' <<< "$dynamic" | sort)
}
common=(libdrm liblog libcutils libc++ libsync libc libm libdl)
check_elf lib64/libgallium_dri.so libgallium_dri.so "${common[@]}" libz
check_elf lib64/egl/libEGL_mesa.so libEGL.so "${common[@]}" libnativewindow libhardware libui libgallium_dri
for name in libGLESv1_CM libGLESv2; do
    check_elf "lib64/egl/${name}_mesa.so" "$name.so" libc libgallium_dri
done
check_elf lib64/hw/vulkan.freedreno.so libvulkan_freedreno.so \
    libhardware liblog libnativewindow libsync libm libdl libc
install -m644 "$here/Android.bp.in" Android.bp
mv -Tn -- "$tmp/$prefix" "$out"
[[ ! -e $tmp/$prefix ]]
echo "Staged arm64 Mesa modules and notices in $out"
