TARGET_BOARD_PLATFORM := pineapple
TARGET_KERNEL_VERSION := 6.1
TARGET_USES_KERNEL_PLATFORM := false
TARGET_IS_TABLET := true
TARGET_NO_TELEPHONY := true
TARGET_DISABLES_GMS := false
# The Wi-Fi tablet does not select Xiaomi's eSIM or phone UDFPS HALs.
PRODUCT_SOURCE_ROOT_DIRS += -hardware/xiaomi/packages/EsimSwitcher \
    -hardware/xiaomi/fingerprint -hardware/xiaomi/aidl/fingerprint \
    -hardware/xiaomi/hidl/biometrics/fingerprint -hardware/xiaomi/aidl/touch \
    -hardware/xiaomi/packages/Euicc
PRODUCT_SOONG_NAMESPACES += hardware/qcom/wlan/qcwcn/wpa_supplicant_8_lib
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, device/uke/delano/uke.mk)
$(call inherit-product, vendor/aospa/target/product/aospa-target.mk)
PRODUCT_DEVICE := uke
PRODUCT_NAME := aospa_uke
PRODUCT_BRAND := POCO
PRODUCT_MANUFACTURER := Xiaomi
PRODUCT_MODEL := POCO Pad X1

PRODUCT_GMS_CLIENTID_BASE := android-xiaomi
PRODUCT_BUILD_USERDATA_IMAGE := false
PRODUCT_PACKAGE_OVERLAYS += device/uke/delano/overlay
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.freeform_window_management.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.freeform_window_management.xml \
    frameworks/native/data/etc/android.software.activities_on_secondary_displays.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.activities_on_secondary_displays.xml
