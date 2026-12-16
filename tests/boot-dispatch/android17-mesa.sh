#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Pass an extracted Android 17 runtime (apex, system, generated,
# qemu-aarch64-static), pinned ROM references (graphics, bootctl) and the
# Bionic arm64 build of android17-mesa.cpp linked to libdl and libdl_android.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 5 ]]; then
    echo "Usage: ${0##*/} LINARO_TGZ TURNIP_USR_SHARE RUNTIME_ROOT ROM_REFS PROBE" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$here/../../boot/android17/msm
runtime=$(realpath -e -- "$3")
refs=$(realpath -e -- "$4")
probe=$(realpath -e -- "$5")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
staged=$tmp/mesa
reject() {
    if "$profile/prepare-mesa.sh" "$@" > "$tmp/log" 2>&1; then
        echo "Unexpected staging success" >&2
        exit 1
    fi
}
reject /dev/null "$2" "$staged"
printf 'bad archive\n' > "$tmp/wrong"
reject "$tmp/wrong" "$2" "$staged"
grep -Fq 'Unexpected Linaro archive' "$tmp/log"
mkdir -p "$tmp/bad/uke-gbos-turnip-android"
ln -s "$(realpath -e -- "$2")/licenses" "$tmp/bad/licenses"
touch "$tmp/bad/uke-gbos-turnip-android/libvulkan_freedreno.so"
reject "$1" "$tmp/bad" "$staged"
grep -Fq 'lib64/hw/vulkan.freedreno.so: FAILED' "$tmp/log"
[[ ! -e $staged ]]
"$profile/prepare-mesa.sh" "$1" "$2" "$staged"
reject "$1" "$2" "$staged"
(cd "$staged" && sha256sum --strict -c --quiet "$profile/mesa.sha256")
cmp "$staged/Android.bp" "$profile/Android.bp.in"
[[ $(find "$staged" -type f | wc -l) == 11 ]]
[[ -z $(find "$staged" -type l -print -quit) ]]
vendor=$tmp/vendor/lib64
mkdir -p "$vendor"
cp -R "$staged/lib64/." "$vendor/"
for lib in android.hardware.common-V2-ndk android.hardware.graphics.allocator-V2-ndk \
           android.hardware.graphics.allocator@{2,3,4}.0 android.hardware.graphics.common-V7-ndk \
           android.hardware.graphics.common@1.{0,1,2} android.hardware.graphics.mapper@{2.0,2.1,3.0,4.0} \
           libbase libc++ libcutils libdrm libgralloctypes libhardware libhidlbase libui libutils libz; do
    setname=graphics
    case "$lib" in
        libbase|libc++|libcutils|libhidlbase|libutils|libz) setname=bootctl ;;
    esac
    path=vendor/lib64/$lib.so
    expected=$(awk -F '\t' -v p="$path" '$4==p {print $1}' "$here/android17-vm-$setname.tsv")
    install -m600 "$refs/$setname/$path" "$tmp/$path"
    [[ $(sha256sum < "$tmp/$path") == "$expected  -" ]] || { echo "Mismatch $path" >&2; exit 1; }
done

# Keep the executable in the system section of ld.config.txt. The probe
# explicitly selects sphal. No LD_LIBRARY_PATH, host devices or network.
run() {
    timeout -k 2 12 bwrap --unshare-all --die-with-parent --clearenv \
        --ro-bind "$runtime/qemu-aarch64-static" /qemu \
        --ro-bind "$runtime/apex" /apex --ro-bind "$runtime/system/lib64" /system/lib64 \
        --ro-bind "$runtime/generated" /linkerconfig --ro-bind "$tmp/vendor" /vendor \
        --ro-bind "$probe" /system/bin/uke-mesa-probe --dev /dev --proc /proc --tmpfs /tmp \
        -- /qemu /system/bin/uke-mesa-probe
}
run | tee "$tmp/result"
grep -Fxq 'PASS Vulkan instance' "$tmp/result"
[[ $(grep -c '^PASS sphal ' "$tmp/result") == 4 ]]
mv "$vendor/libz.so" "$tmp/removed"
if run > "$tmp/log" 2>&1; then exit 1; fi
grep -Fq 'library "libz.so" not found' "$tmp/log"
echo 'PASS input rejection, module staging, Bionic loader and missing dependency checks'
echo 'No device, GPU rendering, buffer import or display test.'
