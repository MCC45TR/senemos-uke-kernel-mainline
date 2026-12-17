#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Parse Soong's --dumpvars-mode output strictly as text, never as shell input.
set -Eeuo pipefail
export LC_ALL=C
product=lineage_uke_senemos
vendor_images=0
if [[ ${1:-} == --penguin ]]; then
    product=aospa_uke_senemos
    shift
    if [[ ${1:-} == --vendor ]];then vendor_images=1;shift;fi
fi
empty=(TARGET_KERNEL_PLATFORM_SOURCE TARGET_PREBUILT_KERNEL BOARD_PREBUILT_DTBOIMAGE
       BOARD_VENDOR_KERNEL_MODULES BOARD_VENDOR_RAMDISK_KERNEL_MODULES
       BOARD_AVB_MAKE_VBMETA_IMAGE_ARGS BUILDING_BOOT_IMAGE BUILDING_INIT_BOOT_IMAGE
       BUILDING_VENDOR_BOOT_IMAGE BUILDING_RECOVERY_IMAGE BUILDING_VBMETA_IMAGE
       BUILDING_SYSTEM_DLKM_IMAGE BUILDING_VENDOR_DLKM_IMAGE BUILDING_VENDOR_IMAGE
       BUILDING_ODM_IMAGE BUILDING_USERDATA_IMAGE BUILDING_SUPER_EMPTY_IMAGE
       BUILDING_RAMDISK_IMAGE BUILDING_VENDOR_KERNEL_BOOT_IMAGE BUILDING_ODM_DLKM_IMAGE)
if [[ $product == aospa_uke_senemos ]]; then
    empty+=(TARGET_KERNEL_SOURCE BOARD_PREBUILT_DTBIMAGE_DIR LOCAL_KERNEL
            BOARD_VENDOR_KERNEL_MODULES_LOAD BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD)
fi
vars=(TARGET_DEVICE TARGET_ARCH PLATFORM_SDK_VERSION TARGET_PRODUCT PRODUCT_MODEL
      TARGET_NO_KERNEL TARGET_NO_KERNEL_OVERRIDE BOARD_AVB_ENABLE AB_OTA_PARTITIONS
      BUILDING_SYSTEM_IMAGE BUILDING_PRODUCT_IMAGE BUILDING_SYSTEM_EXT_IMAGE PRODUCT_BUILD_SUPER_PARTITION
      PRODUCT_PACKAGES PRODUCT_VENDOR_PROPERTIES TARGET_SYSTEM_PROP PRODUCT_COPY_FILES
      BOARD_VENDOR_SEPOLICY_DIRS TARGET_RECOVERY_FSTAB "${empty[@]}")
if [[ ${1:-} == --vars ]]; then echo "${vars[*]}"; exit 0; fi
[[ $# == 1 ]] || exit 2
die() { echo "Invalid Android product selection: $*" >&2; exit 1; }
declare -A data
i=0
while IFS= read -r line; do
    [[ $i -lt ${#vars[@]} ]] || die 'extra output'
    key=${vars[i++]}
    [[ $line == "$key='"*"'" ]] || die "$key"
    value=${line#*\'}
    data[$key]=${value%\'}
done < "$1"
[[ $i -eq ${#vars[@]} ]] || die 'missing variables'
for key in "${empty[@]}"; do
    if (( vendor_images )) && [[ $key == BUILDING_VENDOR_IMAGE || $key == BUILDING_ODM_IMAGE ]];then
        [[ ${data[$key]} == true ]] || die "$key"
        continue
    fi
    [[ -z ${data[$key]} ]] || die "$key"
done
[[ ${data[TARGET_DEVICE]} == uke && ${data[TARGET_ARCH]} == arm64 &&
   ${data[PLATFORM_SDK_VERSION]} == 37 && ${data[TARGET_PRODUCT]} == "$product" &&
   ${data[PRODUCT_MODEL]} == 'POCO Pad X1' && ${data[TARGET_NO_KERNEL]} == true &&
   ${data[TARGET_NO_KERNEL_OVERRIDE]} == true && ${data[BOARD_AVB_ENABLE]} == true ]] || die 'identity or kernel'
[[ ${data[BUILDING_SYSTEM_IMAGE]} == true && ${data[BUILDING_PRODUCT_IMAGE]} == true &&
   ${data[BUILDING_SYSTEM_EXT_IMAGE]} == true && ${data[PRODUCT_BUILD_SUPER_PARTITION]} == false ]] || die 'framework images'
read -r -a parts <<< "${data[AB_OTA_PARTITIONS]}"
[[ ${#parts[@]} == 3 && " ${parts[*]} " == *' system '* &&
   " ${parts[*]} " == *' system_ext '* && " ${parts[*]} " == *' product '* ]] || die 'partition list'
requires() {
    local list=$1 item
    shift
    for item; do [[ " ${data[$list]} " == *" $item "* ]] || die "$item"; done
}
requires PRODUCT_PACKAGES com.android.hardware.graphics.composer.drm_hwcomposer \
    android.hardware.graphics.allocator-service.minigbm mapper.minigbm gralloc.minigbm \
    libgallium_dri libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa vulkan.freedreno \
    FrameworksResUke SettingsProviderResUke
requires PRODUCT_VENDOR_PROPERTIES ro.hardware.egl=mesa ro.hardware.vulkan=freedreno ro.hardware.gralloc=minigbm
requires BOARD_VENDOR_SEPOLICY_DIRS device/uke/senemos/msm/sepolicy device/uke/senemos/msm/mesa-sepolicy
if (( vendor_images ));then
    requires BOARD_VENDOR_SEPOLICY_DIRS vendor/uke/qtee/sepolicy
    requires PRODUCT_PACKAGES libqcomtee libminkadaptor libukeqtee-client libkeymasterdeviceutils \
        qseecomd libqtikeymint android.hardware.security.keymint-service-qti \
        android.hardware.security.keymint-service-qti.xml android.hardware.gatekeeper-service-qti
fi
read -r -a modules <<< "${data[PRODUCT_PACKAGES]}"
for item in "${modules[@]}"; do
    case ${item%%:*} in
        vendor.qti.hardware.display.allocator-service*|vendor.qti.hardware.display.composer-service*|\
        android.hardware.graphics.mapper@4.0-impl-qti-display|libEGL_adreno|libGLES*_adreno|\
        gralloc.default|libgralloc.qti|vulkan.adreno|init.qti.display_boot.*) die "$item" ;;
    esac
done
read -r -a properties <<< "${data[PRODUCT_VENDOR_PROPERTIES]}"
for item in "${properties[@]}"; do
    case $item in
        ro.hardware.egl=mesa|ro.hardware.vulkan=freedreno|ro.hardware.gralloc=minigbm) ;;
        ro.hardware.egl=*|ro.hardware.vulkan=*|ro.hardware.gralloc=*) die "$item" ;;
    esac
done
[[ ${data[TARGET_SYSTEM_PROP]} != *device/xiaomi/uke/configs/properties/system.prop* &&
   " ${data[PRODUCT_COPY_FILES]} " != *':kernel '* && ${data[PRODUCT_COPY_FILES]} != *:kernel:* &&
   ${data[PRODUCT_COPY_FILES]} != */etc/init/init.qti.graphics.rc* ]] || die 'reference OTA, kernel or init'
here=$(cd -- "$(dirname -- "$0")" && pwd)
storage=device/uke/senemos-storage
fstab=$storage/first_stage_ramdisk/fstab.qcom
[[ ${data[TARGET_RECOVERY_FSTAB]} == "$fstab" ]] || die 'recovery fstab'
paths=$(jq -er '.second_stage.product | keys[]' "$here/storage.json")
declare -A expected=(
    [vendor_ramdisk/first_stage_ramdisk/fstab.qcom]=$fstab
    [vendor/etc/fstab.qcom]=$fstab
    [vendor/etc/charger_fw_fstab.qti]=vendor/xiaomi/sm8635-common/proprietary/vendor/etc/charger_fw_fstab.qti
    [recovery/root/vendor/etc/charger_fstab.qti]=device/xiaomi/sm8635-common/charger_fstab.qti
)
while read -r path; do expected[$path]=$storage/$path; done <<< "$paths"
if (( vendor_images ));then
    while read -r sum file;do
        expected[vendor/firmware/$file]=vendor/uke/qtee/vendor/firmware/$file
    done <"$here/../../initramfs/android/uke-android17-display.sha256"
    for path in vendor/etc/init/hw/init.qti.kernel.rc vendor/etc/ueventd.rc vendor/etc/init/android.hardware.{gatekeeper,security.keymint}-service-qti.rc;do
        expected[$path]=vendor/uke/qtee/$path
    done
fi
read -r -a copies <<< "${data[PRODUCT_COPY_FILES]}"
for item in "${copies[@]}"; do
    dest=${item#*:}
    dest=${dest%%:*}
    if [[ $dest == vendor/firmware/* && ${expected[$dest]+yes} ]];then
        [[ ${item%%:*} == "${expected[$dest]}" ]] || die "$dest"
        expected[$dest]=''
    fi
    case $dest in
        vendor/etc/fstab.*|odm/etc/fstab.*|vendor_ramdisk/first_stage_ramdisk/fstab.*|*/etc/*charger*fsta*|*/etc/init/*.rc|vendor/etc/ueventd.rc)
            if [[ -n ${expected[$dest]+x} ]]; then
                [[ ${item%%:*} == "${expected[$dest]}" ]] || die "$dest"
                expected[$dest]=''
            elif [[ $dest != */etc/init/*.rc && $dest != vendor/etc/ueventd.rc ]]; then
                die "$dest"
            fi ;;
    esac
done
for path in "${!expected[@]}"; do [[ -z ${expected[$path]} ]] || die "missing $path"; done
if (( vendor_images ));then
    echo 'Verified Uke framework, vendor and ODM build selection'
else
    echo 'Verified Uke framework build selection'
fi
