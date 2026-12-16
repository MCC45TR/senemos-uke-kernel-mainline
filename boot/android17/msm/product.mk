# SPDX-License-Identifier: MIT
# Optional Android 17 native graphics profile for the Senemos DRM/MSM driver.
# Include in the product instead of the KGSL and Qualcomm display HAL selection.
# The ROM must supply matching arm64 Mesa EGL, GLES and Turnip modules.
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
