# SPDX-License-Identifier: MIT
# Optional Android 17 native graphics profile for the Senemos DRM/MSM driver.
# Include in the product instead of the KGSL and Qualcomm display HAL selection.
# For the pinned arm64 provider, run prepare-mesa.sh with vendor/uke/mesa
# as the new directory and set UKE_USE_STAGED_MESA := true before inclusion.
ifeq ($(UKE_USE_STAGED_MESA),true)
ifeq ($(wildcard vendor/uke/mesa/Android.bp),)
$(error Missing staged vendor/uke/mesa/Android.bp)
endif
PRODUCT_SOONG_NAMESPACES += vendor/uke/mesa
# The standalone Turnip build uses the CrOS metadata entry point. Build it
# from the same minigbm as Mapper5 so both consume identical buffer handles.
PRODUCT_PACKAGES += libgallium_dri gralloc.minigbm
endif

$(call soong_config_set,minigbm,platform,msm)

PRODUCT_PACKAGES += \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    android.hardware.graphics.allocator-service.minigbm \
    mapper.minigbm \
    libEGL_mesa \
    libGLESv1_CM_mesa \
    libGLESv2_mesa \
    vulkan.freedreno

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.gralloc=minigbm \
    ro.hardware.egl=mesa \
    ro.hardware.vulkan=freedreno
