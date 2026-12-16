#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the product selection and the AOSP HAL source interfaces on a PC.
# The required ROM renderer modules need a separate full product build.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]] || { echo "Usage: ${0##*/} ANDROID_17_SOURCE_ROOT" >&2; exit 2; }
aosp=$(realpath -e -- "$1")
hwc=$aosp/external/drm_hwcomposer
gbm=$aosp/external/minigbm
mesa=$aosp/external/mesa3d
here=$(cd -- "$(dirname -- "$0")/../../boot/android17/msm" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
# Observe Make variable expansion without importing arbitrary product hooks.
cat > Makefile <<'MAKE'
PRODUCT_PACKAGES := SystemUI
PRODUCT_VENDOR_PROPERTIES := ro.product.device=uke
PRODUCT_SOONG_NAMESPACES := device/xiaomi/uke
soong_config_set = $(info select $(1) $(2) $(3))
include $(profile)
all:
	@printf '%s\n' $(PRODUCT_PACKAGES) $(PRODUCT_VENDOR_PROPERTIES) $(PRODUCT_SOONG_NAMESPACES)
MAKE
select_provider() {
    make -s -rR UKE_USE_STAGED_MESA="$1" profile="$here/product.mk"
}
select_provider false > external
grep -Fxq libEGL_mesa external
if grep -Fxq -e vendor/uke/mesa -e libgallium_dri -e gralloc.minigbm external; then exit 1; fi
if select_provider true > missing 2>&1; then exit 1; fi
grep -Fq 'Missing staged vendor/uke/mesa/Android.bp' missing
mkdir -p vendor/uke/mesa
cp "$here/Android.bp.in" vendor/uke/mesa/Android.bp
select_provider true > selected
grep -Fxq device/xiaomi/uke selected
grep -Fxq 'select minigbm platform msm' selected
for entry in vendor/uke/mesa SystemUI ro.product.device=uke ro.hardware.egl=mesa ro.hardware.vulkan=freedreno \
             ro.hardware.gralloc=minigbm libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa vulkan.freedreno; do
    grep -Fxq "$entry" selected
done
module() {
    grep -Fxq "$1" selected
    grep -Fq "name: \"$1\"," "$2"
}
module gralloc.minigbm "$gbm/Android.bp"
for name in libgallium_dri libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa vulkan.freedreno; do
    module "$name" vendor/uke/mesa/Android.bp
done
module com.android.hardware.graphics.composer.drm_hwcomposer "$hwc/Android.bp"
module android.hardware.graphics.allocator-service.minigbm "$gbm/cros_gralloc/aidl/Android.bp"
module mapper.minigbm "$gbm/cros_gralloc/mapper_stablec/Android.bp"
grep -Fq 'soong_config_variable("minigbm", "platform")' "$gbm/Android.bp"
grep -Fq '"msm": msm_cflags' "$gbm/Android.bp"
grep -Fq 'drmIoctl(bo->drv->fd, DRM_IOCTL_MSM_GEM_NEW, &req)' "$gbm/msm.c"
grep -Eiq 'chip_id=0x43030b00([,)]|$)' "$mesa/src/freedreno/common/freedreno_devices.py"
grep -Eq '^service vendor[.]hwcomposer-3 ' "$hwc/hwc3/hwc3-drm.rc"
grep -Eq '^service vendor[.]graphics[.]allocator ' "$gbm/cros_gralloc/aidl/allocator.rc"
grep -Fq '<version>5</version>' "$hwc/hwc3/hwc3-drm.xml"
grep -Fq '<version>3</version>' "$gbm/cros_gralloc/aidl/allocator.xml"
grep -Fq '<instance>minigbm</instance>' "$gbm/cros_gralloc/mapper_stablec/mapper.minigbm.xml"
grep -Fxq 'mapper/minigbm u:object_r:hal_graphics_mapper_service:s0' "$here/sepolicy/service_contexts"
grep -Fxq 'allow hal_graphics_allocator_client hal_graphics_allocator_default_tmpfs:file { read write map getattr };' \
    "$here/sepolicy/hal_graphics_allocator_default.te"
fc=$tmp/file_contexts
cat "$here"/{sepolicy,mesa-sepolicy}/file_contexts > "$fc"
allocator=/vendor/bin/hw/android.hardware.graphics.allocator-service.minigbm
[[ $(matchpathcon -n -f "$fc" "$allocator") == u:object_r:hal_graphics_allocator_default_exec:s0 ]]
for path in /vendor/lib{,64}/{hw/mapper.minigbm,libminigbm_gralloc,libminigbm_gralloc4_utils}.so; do
    [[ $(matchpathcon -n -f "$fc" "$path") == u:object_r:same_process_hal_file:s0 ]]
done
for lib in hw/gralloc.minigbm hw/vulkan.freedreno libgallium_dri libdrm libui \
           android.hardware.graphics.allocator@{2,3,4}.0; do
    [[ $(matchpathcon -n -f "$fc" "/vendor/lib64/$lib.so") == u:object_r:same_process_hal_file:s0 ]]
done
for lib in libui.so.bak libdrmutils.so hw/vulkan.other.so android.hardware.graphics.allocator@5.0.so; do
    if matchpathcon -n -f "$fc" "/vendor/lib64/$lib" | grep -q same_process_hal_file; then exit 1; fi
done
if matchpathcon -n -f "$fc" "$allocator.bak" | grep -q hal_graphics_allocator_default_exec; then exit 1; fi
echo 'PASS Make selection, AOSP DRM and minigbm interfaces, Mesa chip ID and HAL labels'
echo 'No Soong build, Mesa module availability or hardware rendering claim.'
