#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline PC-only renderer for the ARM64 VKMS guest. Never install on Uke.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 ]] || { echo "Usage: $0 ANDROID_ROOT NDK_R28C_ZIP UKE_REFERENCE NEW_LIBDIR" >&2;exit 2; }
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
projects=$(realpath -e "$1/.repo/projects")
archive=$(realpath -e "$2")
vendor=$(realpath -e "$3/graphics/vendor/lib64")
out=$(realpath -e "$(dirname "$4")")/$(basename "$4")
[[ ! -e $out && ! -L $out && $out != *[[:space:]]* ]]
[[ $(meson --version) == 1.9.1 ]]
[[ $(sha256sum <"$archive") == 'dfb20d396df28ca02a8c708314b814a4d961dc9074f9a161932746f815aa552f  -' ]]
[[ $(sha256sum <"$vendor/libdrm.so") == '3f9c4626c6b83806938df8a888f571c509e88acf4b15bd00703d1902c3166dc6  -' ]]
work=$(mktemp -d "$(dirname "$out")/.softpipe.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
mkdir src drm lib pkg
git --git-dir="$projects/external/mesa3d.git" archive 6da22ebd1196ed8219b40d244ad9a15b58b2620e |tar -xC src
patch --batch -d src -p1 --fuzz=0 <"$here/android17-penguin-vkms.patch"
git --git-dir="$projects/external/libdrm.git" archive bd8ced7aa3ee9a44091e261764338685afb75375 \
    include xf86drm.h xf86drmMode.h libsync.h |tar -xC drm
unzip -q "$archive" 'android-ndk-r28c/toolchains/llvm/prebuilt/linux-x86_64/*' \
    -x '*/sysroot/usr/lib/i686*' '*/sysroot/usr/lib/x86*' '*/sysroot/usr/lib/arm-linux*'
ln -s android-ndk-r28c/toolchains/llvm/prebuilt/linux-x86_64 ndk
install -m644 "$vendor/libdrm.so" lib/
cat >pkg/libdrm.pc <<EOF
Name: libdrm
Description: Android libdrm headers and vendor ELF
Version: 2.4.124
Cflags: -I$PWD/drm -I$PWD/drm/include/drm
Libs: -ldrm
EOF
cat >pkg/zlib.pc <<EOF
Name: zlib
Description: NDK zlib
Version: $(awk '/^#define ZLIB_VERSION /{gsub(/"/,"",$3);print $3}' ndk/sysroot/usr/include/zlib.h)
Libs: -lz
EOF
cat >cross <<EOF
[binaries]
c = '$PWD/ndk/bin/aarch64-linux-android35-clang'
cpp = '$PWD/ndk/bin/aarch64-linux-android35-clang++'
ar = '$PWD/ndk/bin/llvm-ar'
strip = '$PWD/ndk/bin/llvm-strip'
pkg-config = '/usr/bin/pkg-config'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = '$PWD/pkg'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
[built-in options]
c_args = ['-DANDROID_API_LEVEL=37']
cpp_args = ['-DANDROID_API_LEVEL=37']
c_link_args = ['-Wl,-z,max-page-size=16384','-Wl,--library-path=$PWD/lib']
cpp_link_args = ['-Wl,-z,max-page-size=16384','-Wl,--library-path=$PWD/lib','-static-libstdc++']
EOF
meson setup build src --cross-file cross --buildtype=release --wrap-mode=nofallback \
    -Dplatforms=android -Dplatform-sdk-version=37 -Dandroid-stub=true -Dandroid-libbacktrace=disabled \
    -Dgallium-drivers=softpipe -Dvulkan-drivers= -Dllvm=disabled -Dglx=disabled -Dgbm=disabled \
    -Degl=enabled -Dgles1=enabled -Dgles2=enabled -Dopengl=false -Dshared-glapi=enabled \
    -Dexpat=disabled -Dzstd=disabled -Dvideo-codecs= -Dbuild-tests=false
ninja -C build -j"${JOBS:-8}"
meson install -C build --destdir "$PWD/dest" --strip --no-rebuild
# The Android stub targets are link-time interfaces only. Export exactly
# the renderer libraries, linked against Android's real runtime SONAMEs.
mkdir checked
cd checked
for file in lib{EGL,GLESv1_CM,GLESv2,gallium_dri}.so;do
    install -m644 "../dest/usr/local/lib/$file" .
    readelf -hW "$file" |grep -Eq 'Machine: +AArch64$'
    readelf -lW "$file" |awk '$1=="LOAD" {n++;if ($NF!="0x4000")exit 1} END{if (!n)exit 1}'
    dyn=$(readelf -dW "$file")
    [[ $(awk '/\(SONAME\)/ {print $5}' <<<"$dyn") == "[$file]" ]]
    if grep -Eq 'RPATH|RUNPATH|libc\+\+_shared' <<<"$dyn";then exit 1;fi
    if grep -aFq "$work" "$file";then echo "Build directory leaked into $file" >&2;exit 1;fi
done
strings libgallium_dri.so |grep -Fx softpipe >/dev/null
sha256sum lib*.so >softpipe.sha256
[[ $(sha256sum <softpipe.sha256) == "4b71d6162498b59842af0de702b9e1832c7eea24cfa0eff4d756e9b67eed0bd2  -" ]] || { echo "Unexpected VKMS renderer build" >&2;exit 1; }
cd ..
mv -nT checked "$out"
[[ ! -e checked ]]
