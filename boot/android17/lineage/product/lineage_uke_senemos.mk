# SPDX-License-Identifier: MIT
# Android 17 framework partitions for the POCO Pad X1.
# Inherit the device overlays without importing the stock build identity.
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, vendor/lineage/config/common_full_tablet_wifionly.mk)
$(call inherit-product, device/xiaomi/uke/device.mk)

PRODUCT_DEVICE := uke
PRODUCT_NAME := lineage_uke_senemos
PRODUCT_BRAND := POCO
PRODUCT_MANUFACTURER := Xiaomi
PRODUCT_MODEL := POCO Pad X1
PRODUCT_SOONG_NAMESPACES += device/xiaomi/uke
