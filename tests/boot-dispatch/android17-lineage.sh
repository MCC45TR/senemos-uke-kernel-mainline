#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only check of the pinned Uke Make inputs. This does not invoke Soong.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 ]] || { echo "Usage: $0 PROBED_ANDROID_ROOT XIAOMI_VENDOR_ROOT" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")/../../boot/android17/lineage" && pwd)
source_root=$(realpath -e "$1")
vendor=$(realpath -e "$2")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
mkdir -p .repo vendor/uke/mesa
for file in uke/{BoardConfig.mk,device.mk,configs/properties/{odm,system}.prop} \
            sm8635-common/{BoardConfigCommon.mk,common.mk,configs/vintf/manifest.xml}; do
    install -Dm600 "$source_root/device/xiaomi/$file" "device/xiaomi/$file"
done
for target in uke sm8635-common; do
    for file in BoardConfigVendor.mk "$target-vendor.mk"; do
        install -Dm600 "$vendor/$target/$file" "vendor/xiaomi/$target/$file"
    done
done
sha256sum --strict --quiet -c - <<'SUM'
2ce94b92b85de0e8483636e1649e8a6f539b7a13fff188a54c4d9369cf75bdb5  device/xiaomi/sm8635-common/BoardConfigCommon.mk
96ce40a1f0fa3a9fe3a503c1295d6ff9ad63d5ef27154de86ec936b695696acf  device/xiaomi/uke/BoardConfig.mk
31932b8ede523a06046fb6287bdaf6495bf50508dd849cb619aec7ea7d61bdec  vendor/xiaomi/sm8635-common/BoardConfigVendor.mk
281104d4cd77fe4bf7b28454c917048dbe71b109aecc82cd172cfaa15a86e694  vendor/xiaomi/sm8635-common/sm8635-common-vendor.mk
c5685219604439799b9c69379176dfa4b030ce4545825a2a5ded2e49169d64c2  vendor/xiaomi/uke/BoardConfigVendor.mk
dd087d6e4c9511a95787161406770873b2dbadf3fd3ec2af8f4882d4c0166abc  vendor/xiaomi/uke/uke-vendor.mk
SUM
bash "$here/stage.sh"
bash "$here/stage.sh"
cp "$here/../msm/Android.bp.in" vendor/uke/mesa/Android.bp
# Keep the test independent of the full platform checkout.
for file in device/qcom/sepolicy_vndr/SEPolicy.mk vendor/lineage/config/BoardConfigReservedSize.mk; do
    install -Dm600 /dev/null "$file"
done
for part in vendor ramdisk; do
    dir=device/xiaomi/uke-kernel/modules/$part
    mkdir -p "$dir"
    touch "$dir/reference.ko"
    echo reference.ko > "$dir/modules.load"
    echo reference.ko > "$dir/modules.load.recovery"
done
cat > Makefile <<'MK'
PLATFORM_SDK_VERSION := 37
BUILDING_SYSTEM_IMAGE := true
BUILDING_PRODUCT_IMAGE := true
BUILDING_SYSTEM_EXT_IMAGE := true
TARGET_PRODUCT := lineage_uke_senemos
PRODUCT_PACKAGES := SystemUI
PRODUCT_COPY_FILES :=
TARGET_COPY_OUT_VENDOR := vendor
TARGET_COPY_OUT_VENDOR_RAMDISK := vendor_ramdisk
TARGET_COPY_OUT_RECOVERY := recovery
TARGET_COPY_OUT_ODM := odm
soong_config_set = $(if $(filter minigbm,$(1)),$(eval selected_gbm := $(3)))
inherit-product = $(info inherit $(strip $(1)))
include device/uke/senemos/lineage_uke_senemos.mk
TARGET_DEVICE := $(PRODUCT_DEVICE)
include device/uke/senemos/uke.mk
include device/uke/senemos/common.mk
include vendor/xiaomi/uke/uke-vendor.mk
include device/xiaomi/uke/BoardConfig.mk
ifeq ($(strip $(BOARD_VENDOR_KERNEL_MODULES)),)
$(error Missing reference modules)
endif
include vendor/extra/BoardConfigExtra.mk
ifneq ($(selected_gbm),msm)
$(error Missing MSM selection)
endif
$(foreach p,BOOT INIT_BOOT VENDOR_BOOT RECOVERY VBMETA VENDOR_DLKM SYSTEM_DLKM VENDOR ODM USERDATA,$(if $(filter false,$(PRODUCT_BUILD_$(p)_IMAGE)),,$(error Unexpected $(p) image)))
$(foreach v,$(VARS),$(file >>values,$(v)='$(strip $($(v)))'))
all: ; @:
MK
verify() { bash "$here/verify-product.sh" "$1"; }
make -s -rR VARS="$(bash "$here/verify-product.sh" --vars)" > selection
for file in device/uke/senemos/{uke,common}.mk vendor/xiaomi/uke/uke-vendor.mk; do
    grep -Fxq "inherit $file" selection
done
verify values
for bad in "PRODUCT_PACKAGES:vendor.qti.hardware.display.composer-service" \
           "PRODUCT_COPY_FILES:prebuilt:vendor/etc/fstab.qcom" "PRODUCT_COPY_FILES:other:odm/etc/fstab.uke" \
           "PRODUCT_COPY_FILES:original:odm/etc/init/init.cirrus.rc" "TARGET_RECOVERY_FSTAB:original" \
           "PRODUCT_COPY_FILES:prebuilt:kernel" "PRODUCT_VENDOR_PROPERTIES:ro.hardware.egl=adreno" \
           "BOARD_AVB_MAKE_VBMETA_IMAGE_ARGS:--flags 3" "AB_OTA_PARTITIONS:abl" \
           "TARGET_PREBUILT_KERNEL:prebuilt" "BUILDING_BOOT_IMAGE:true" \
           "TARGET_SYSTEM_PROP:device/xiaomi/uke/configs/properties/system.prop"; do
    sed "/^${bad%%:*}=/s|'$| ${bad#*:}'|" values > rejected
    if verify rejected 2>/dev/null; then exit 1; fi
done
sed 's/mapper.minigbm /mapper.other /' values > rejected
if verify rejected 2>/dev/null; then exit 1; fi
for pass in 1 2; do bash "$here/../penguin/stage.sh"; done
grep -Fq 'symlink_target: "/vendor/lib64/libvndfwk_detect_jni.qti_vendor.so"' device/uke/penguin/Android.bp
grep -Fxq 'PRODUCT_SOONG_NAMESPACES += hardware/qcom/wlan/qcwcn/wpa_supplicant_8_lib' device/uke/penguin/aospa_uke_senemos.mk
install -Dm600 /dev/null device/qcom/common/sepolicy/SEPolicy.mk
sed -e 's/lineage_uke_senemos/aospa_uke_senemos/g' \
    -e 's|device/uke/senemos/|device/uke/penguin/|g' \
    -e '/^include device\/xiaomi\/uke\/BoardConfig.mk/,/^include vendor\/extra\/BoardConfigExtra.mk/c include device/uke/penguin/board.mk' \
    -e 's/>>values/>>penguin.values/' Makefile >Penguin.mk
cat >>Penguin.mk <<'MK'
ifneq ($(TARGET_IS_TABLET)/$(TARGET_NO_TELEPHONY)/$(TARGET_KERNEL_VERSION)/$(TARGET_BOARD_PLATFORM),true/true/7.3/pineapple)
$(error Unexpected PenguinOS platform)
endif
ifneq ($(TARGET_USES_KERNEL_PLATFORM)/$(BOARD_EXCLUDE_KERNEL_FROM_RECOVERY_IMAGE),false/)
$(error Unexpected device kernel or recovery)
endif
MK
penguin=(bash "$here/verify-product.sh" --penguin)
make -f Penguin.mk -s -rR VARS="$("${penguin[@]}" --vars)" > penguin.selection
grep -Fxq 'inherit vendor/aospa/target/product/aospa-target.mk' penguin.selection
"${penguin[@]}" penguin.values
sed "/^PRODUCT_PACKAGES=/s/'$/ gralloc.default'/" penguin.values > rejected
if "${penguin[@]}" rejected 2>/dev/null; then exit 1; fi
if verify penguin.values 2>/dev/null; then exit 1; fi
for key in TARGET_KERNEL_SOURCE LOCAL_KERNEL BOARD_PREBUILT_DTBIMAGE_DIR BOARD_VENDOR_KERNEL_MODULES_LOAD BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD; do
    sed "/^$key=/s/''/'unexpected'/" penguin.values > rejected
    if "${penguin[@]}" rejected 2>/dev/null; then exit 1; fi
done
echo 'PASS PenguinOS tablet profile and kernel exclusion checks'
echo '# local' >> vendor/extra/BoardConfigExtra.mk
if bash "$here/stage.sh" >/dev/null 2>&1; then exit 1; fi
grep -Fxq '# local' vendor/extra/BoardConfigExtra.mk
echo 'PASS Uke Make inputs and fourteen negative controls. Full Soong build pending.'
