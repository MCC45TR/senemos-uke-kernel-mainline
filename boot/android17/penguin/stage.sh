#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run from an Android source tree. Keep both Xiaomi git trees intact.
set -Eeuo pipefail
umask 077
export LC_ALL=C
here=$(cd -- "$(dirname -- "$0")" && pwd)
linux=$here/../lineage
bash "$linux/stage.sh"
sha256sum --strict --quiet -c - <<'SUM'
2ce94b92b85de0e8483636e1649e8a6f539b7a13fff188a54c4d9369cf75bdb5  device/xiaomi/sm8635-common/BoardConfigCommon.mk
96ce40a1f0fa3a9fe3a503c1295d6ff9ad63d5ef27154de86ec936b695696acf  device/xiaomi/uke/BoardConfig.mk
SUM
dest=device/uke/penguin
[[ ! -L $dest ]]
tmp=$(mktemp -d device/uke/.penguin.XXXXXXXX)
trap 'if [[ -d $tmp ]]; then find "$tmp" -depth -delete;fi' EXIT
# The OS supplies device/qcom/common at the end of aospa-target.mk.
# Keep the reviewed Uke overlays, protected fstab and Mesa selection.
sed -e 's|device/uke/senemos/common.mk|device/uke/penguin/common.mk|' \
    device/uke/senemos/uke.mk >"$tmp/uke.mk"
sed -e '/^$(call inherit-product, hardware\/qcom-caf\/common\/common.mk)$/d' \
    -e 's|hardware/qcom-caf/sm8650/audio/primary-hal|vendor/qcom/opensource/audio-hal/primary-hal|' \
    -e '/^# Lineage Health$/,/^    vendor.lineage.health-service.default$/d' \
    -e '/^    LineageSDKCommon /d' \
    device/uke/senemos/common.mk >"$tmp/common.mk"
sed -e '/^include vendor\/lineage\/config\/BoardConfigReservedSize.mk$/d' \
    -e '/hardware\/qcom-caf\/common\/vendor_framework_compatibility_matrix.xml/d' \
    -e 's|hardware/qcom-caf/common/compatibility_matrix.xml|device/qcom/vendor-common/compatibility_matrix.xml|' \
    -e '/^BOARD_KERNEL_CMDLINE :=/,/^$/d' \
    -e '/^BOARD_BOOTCONFIG :=/,/^$/d' \
    -e '/^BOARD_INCLUDE_DTB_IN_BOOTIMG :=/d' \
    -e '/^BOARD_USES_GENERIC_KERNEL_IMAGE :=/d' \
    -e '/^BOARD_EXCLUDE_KERNEL_FROM_RECOVERY_IMAGE :=/d' \
    -e '/^include device\/qcom\/sepolicy_vndr\/SEPolicy.mk$/a include device/qcom/common/sepolicy/SEPolicy.mk' \
    device/xiaomi/sm8635-common/BoardConfigCommon.mk >"$tmp/board-common.mk"
source "$here/boot-version.sh"
penguin_check_board_patch "$tmp/board-common.mk"
# Do not read or package an Android GKI, its headers, DTBO or module list.
cat >"$tmp/board.mk" <<'MK'
include device/uke/penguin/board-common.mk
TARGET_BOOTLOADER_BOARD_NAME := uke
TARGET_NO_KERNEL_OVERRIDE := true
TARGET_MOUNT_POINTS_SYMLINKS := false
include vendor/xiaomi/uke/BoardConfigVendor.mk
include device/uke/penguin/board-extra.mk
BOARD_AVB_SYSTEM_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_SYSTEM_EXT_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_PRODUCT_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
MK
sed 's/lineage_uke_senemos/aospa_uke_senemos/g' "$linux/BoardConfigExtra.mk" >"$tmp/board-extra.mk"
cat >"$tmp/Android.bp" <<'BP'
// SPDX-License-Identifier: MIT
install_symlink {
    name: "CneApp.libvndfwk_detect_jni.qti_vendor_symlink",
    vendor: true,
    installed_location: "app/CneApp/lib/arm64/libvndfwk_detect_jni.qti_vendor.so",
    symlink_target: "/vendor/lib64/libvndfwk_detect_jni.qti_vendor.so",
    required: ["libvndfwk_detect_jni.qti_vendor"],
}
BP
cat >"$tmp/AndroidProducts.mk" <<'MK'
PRODUCT_MAKEFILES := $(LOCAL_DIR)/aospa_uke_senemos.mk
MK
cat >"$tmp/aospa_uke_senemos.mk" <<'MK'
# First boot uses the tablet variant without optional Google packages.
TARGET_BOARD_PLATFORM := pineapple
TARGET_KERNEL_VERSION := 7.3
TARGET_USES_KERNEL_PLATFORM := false
TARGET_IS_TABLET := true
TARGET_NO_TELEPHONY := true
TARGET_DISABLES_GMS := true
# The Wi-Fi tablet does not select Xiaomi's eSIM or phone UDFPS HALs.
PRODUCT_SOURCE_ROOT_DIRS += -hardware/xiaomi/packages/EsimSwitcher \
    -hardware/xiaomi/fingerprint -hardware/xiaomi/aidl/fingerprint \
    -hardware/xiaomi/hidl/biometrics/fingerprint -hardware/xiaomi/aidl/touch \
    -hardware/xiaomi/packages/Euicc
PRODUCT_SOONG_NAMESPACES += hardware/qcom/wlan/qcwcn/wpa_supplicant_8_lib
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, device/uke/penguin/uke.mk)
$(call inherit-product, vendor/aospa/target/product/aospa-target.mk)
MK
sed -n '/^PRODUCT_DEVICE := uke$/,$p' "$linux/product/lineage_uke_senemos.mk" |
    sed 's/lineage_uke_senemos/aospa_uke_senemos/g' >>"$tmp/aospa_uke_senemos.mk"
if grep -E 'hardware/qcom-caf|vendor/lineage|include .*uke-kernel' "$tmp"/*.mk; then exit 1; fi
if [[ -e $dest ]]; then
    diff -r --no-dereference "$tmp" "$dest"
else
    mv -Tn "$tmp" "$dest"
    [[ ! -d $tmp ]]
fi
