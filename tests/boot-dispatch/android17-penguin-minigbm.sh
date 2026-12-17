#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Reuse the Android 17 allocator test inputs. Never deploy this driver.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 6 ]] || { echo "Usage: $0 MINIGBM_SOURCE MESA_TEST ANDROID_HEADERS BIONIC ANDROID_RUNTIME SOFTPIPE_LIBDIR" >&2;exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
src=$(realpath -e "$1")
test_root=$(realpath -e "$2")
headers=$(realpath -e "$3")
bionic=$(realpath -e "$4")
runtime=$(realpath -e "$5")
dest=$(realpath -e "$6")/libminigbm_gralloc.so
[[ ! -e $dest && ! -L $dest ]]
gbm=$test_root/gbm
vendor=$test_root/vendor/lib64
source_file=$src/cros_gralloc/cros_gralloc_driver.cc
[[ $(sha256sum <"$source_file") == '401650223bc18bef891b047b73accab7acd8d0aa65c2da017017be1c59544984  -' ]]
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
target=(--target=aarch64-linux-android35 --sysroot="$bionic")
link=(clang++ "${target[@]}" -fuse-ld=lld -nostdlib -shared
      -Wl,--no-undefined,--as-needed,--build-id=sha1,--strip-debug,-z,relro,-z,now,-z,max-page-size=16384
      -Wl,-soname,libminigbm_gralloc.so)
objects=("$gbm"/objects/{amdgpu,backend_mock,dma_heap,drv,drv_array_helpers,drv_helpers,dumb_driver,i915,mediatek,msm,rockchip,vc4,virtgpu,virtgpu_cross_domain,virtgpu_virgl,xe,cros_gralloc_buffer}.o)
deps=("$gbm/objects/cros_gralloc_helpers.o" "$vendor/libdrm.so" "$gbm/lib64/libdmabufheap.so"
      "$vendor"/lib{cutils,gralloctypes}.so "$runtime"/system/lib64/lib{nativewindow,log,sync,binder_ndk}.so
      "$vendor/libc++.so" "$runtime"/apex/com.android.runtime/lib64/bionic/lib{c,m,dl}.so)
"${link[@]}" "${objects[@]}" "$gbm/objects/cros_gralloc_driver.o" "${deps[@]}" -o "$tmp/base.so"
[[ $(sha256sum <"$tmp/base.so") == 'c85cb2bdb58a47237cf542c8915fc0a8fd2c850dc481a4be2ad9715027aa9d28  -' ]]
patch -s --batch --fuzz=0 -o "$tmp/cros_gralloc_driver.cc" "$source_file" <"$here/android17-penguin-minigbm.patch"
inc=(-I"$gbm/include" -I"$gbm/generated" -I"$src" -isystem "$headers/clang")
for path in "$headers"/minigbm-headers/{nativebase,nativewindow,libdrm} "$headers"/binder-*;do
    if [[ -d $path ]];then inc+=(-isystem "$path");fi
done
inc+=(-isystem "$headers/minigbm-headers/libdrm/include/drm" -isystem "$bionic/include"
      -isystem "$bionic/android-uapi" -isystem "$bionic/uapi")
hal=$headers/minigbm-hal-headers
for path in "$hal"/*/ "$hal"/{aidl-support,mapper-utils}/include;do inc+=(-isystem "$path");done
while read -r path;do inc+=(-isystem "$path");done < <(
    find "$hal"/{vndk-graphics,vndk-hidl,vndk-hidl-generated} -type d \( -name gen -o -name include \) |sort)
clang++ "${target[@]}" "${inc[@]}" -mno-outline-atomics -O2 -DNDEBUG -fPIC -fstack-protector-strong \
    -ffunction-sections -fdata-sections -DANDROID_API_LEVEL=37 -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE=1 \
    -DDRV_MSM -DHAS_DMABUF_SYSTEM_HEAP -DQCOM_DISABLE_COMPRESSED_NV12 -std=c++20 -nostdinc++ \
    -fno-exceptions -fno-rtti -I"$gbm/common2" -Wno-invalid-offsetof -Wno-reorder-init-list \
    -I"$src/cros_gralloc" -ffile-prefix-map="$tmp"=vkms -c "$tmp/cros_gralloc_driver.cc" -o "$tmp/driver.o"
"${link[@]}" "${objects[@]}" "$tmp/driver.o" "${deps[@]}" -o "$tmp/driver.so"
[[ $(sha256sum <"$tmp/driver.so") == '46bf0d0a1ed88a2949de729ddd7eefdc1eb3aebab799027a4f95307b75f50d22  -' ]]
install -m644 "$tmp/driver.so" "$dest"
