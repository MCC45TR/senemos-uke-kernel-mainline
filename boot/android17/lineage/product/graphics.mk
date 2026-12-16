# SPDX-License-Identifier: MIT
# Applied inside the common product node, after its direct vendor package
# list is available but before Android resolves product inheritance.
uke_display_packages := \
    android.hardware.graphics.mapper@4.0-impl-qti-display \
    vendor.qti.hardware.display.allocator-service \
    vendor.qti.hardware.display.composer-service \
    vendor.qti.hardware.display.demura-service \
    init.qti.display_boot.rc init.qti.display_boot.sh \
    gralloc.default libgralloc.qti \
    libEGL_adreno libGLESv1_CM_adreno libGLESv2_adreno vulkan.adreno \
    vendor_lib64_libEGL_adreno_so vendor_lib64_libGLESv2_adreno_so
ifneq ($(strip $(filter-out $(PRODUCT_PACKAGES),$(uke_display_packages))),)
$(error Review the Uke display package selection)
endif
PRODUCT_PACKAGES := $(filter-out $(uke_display_packages),$(PRODUCT_PACKAGES))
PRODUCT_COPY_FILES := $(filter-out %/etc/init/init.qti.graphics.rc,$(PRODUCT_COPY_FILES))
UKE_USE_STAGED_MESA := true
include device/uke/senemos/msm/product.mk
