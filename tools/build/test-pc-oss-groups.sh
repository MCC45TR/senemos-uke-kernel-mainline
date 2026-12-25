#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Use a private copy of an extracted /usr/lib/modules/<release> directory.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]]
here=$(dirname "$(realpath -e "$0")")
root=$(realpath -e "$1")
[[ -s $root/config && -s $root/System.map ]]
work=$(mktemp -d)
trap 'find "$work" -xdev -depth -delete' EXIT
cd "$work"
mkdir copy
cp -a --reflink=auto "$root"/{config,System.map,kernel} copy/
bash "$here/pc-oss-groups.sh" copy >positive
[[ $(grep -c '^OSS package check .* passed$' positive) == 14 ]]
negative_count=0
refuse() {
    if bash "$here/pc-oss-groups.sh" copy >negative 2>&1;then
        echo "Unexpected success for group $1" >&2;exit 1
    fi
    grep -Fq "OSS package check $1 " negative
    grep -Fq "failed for $2" negative
    ((++negative_count))
}
number=0
for option in SCSI_UFS_QCOM ATH11K QCOM_FASTRPC USB_DWC3_QCOM SND_SOC_UKE \
        DRM_PANEL_XIAOMI_O82 DRM_MSM QCOM_UKE_MEMLAT QCOM_SPMI_ADC5_GEN3 \
        TOUCHSCREEN_NT36532_UKE UKE_CAMERA_FLICKER SUSPEND BATTERY_QCOM_BATTMGR HID_XIAOMI;do
    ((++number))
    sed "/^CONFIG_$option=/d" "$root/config" >copy/config
    refuse "$(printf '%02d' "$number")" "$option="
done
for option in SCSI_UFS_CRYPTO BLK_INLINE_ENCRYPTION QCOM_INLINE_CRYPTO_ENGINE;do
    sed "/^CONFIG_$option=/d" "$root/config" >copy/config
    refuse 01 "$option="
done
for option in USB_CONFIGFS_F_UVC USB_CONFIGFS_F_UAC2 USB_CONFIGFS_F_HID USB_CONFIGFS_RNDIS;do
    sed "/^CONFIG_$option=/d" "$root/config" >copy/config
    refuse 04 "$option="
done
sed '/^CONFIG_VIDEO_QCOM_IRIS=/d' "$root/config" >copy/config
refuse 06 VIDEO_QCOM_IRIS=
cp "$root/config" copy/config
# Exercise the additional signed parent modules and the USB and audio paths.
while read -r id path;do
    file=copy/kernel/$path.ko.zst
    mv "$file" withheld
    refuse "$id" "$work/$file"
    mv withheld "$file"
done <<'CASES'
01 drivers/soc/qcom/qcom_ice
01 drivers/md/dm-default-key
01 drivers/md/dm-snapshot
04 drivers/usb/dwc3/dwc3
04 drivers/usb/gadget/function/usb_f_midi
04 drivers/usb/gadget/libcomposite
04 drivers/media/common/uvc
04 drivers/usb/gadget/function/u_audio
04 drivers/usb/gadget/function/u_ether
04 drivers/usb/gadget/function/usb_f_uvc
04 drivers/usb/gadget/function/usb_f_uac2
04 drivers/usb/gadget/function/usb_f_hid
04 drivers/usb/gadget/function/usb_f_rndis
05 sound/core/snd-compress
05 sound/soc/qcom/qdsp6/q6apm-dai
05 sound/usb/snd-usb-audio
05 sound/usb/qcom/snd-usb-audio-qmi
05 sound/soc/soc-usb
05 sound/soc/qcom/qdsp6/q6usb
06 drivers/media/platform/qcom/iris/qcom-iris
08 drivers/hwtracing/coresight/coresight-etm4x
08 drivers/soc/qcom/uke-cpucp-log
11 drivers/media/common/uke-camera-flicker-core
11 drivers/media/v4l2-core/v4l2-flash-led-class
12 drivers/soc/qcom/qcom_imem_boot_stats
CASES
# Perturb just one ELF symbol on a disposable copy. The display and GPU
# checks use the same MSM module, so replacing it would fail too early.
while read -r id path symbol;do
    file=copy/kernel/$path.ko.zst
    mv "$file" withheld
    zstd -qdc -- withheld >original.ko
    llvm-objcopy --redefine-sym "$symbol=missing_$symbol" original.ko changed.ko
    zstd -q -c changed.ko >"$file"
    refuse "$id" "$symbol"
    mv withheld "$file"
done <<'SYMBOLS'
01 drivers/soc/qcom/qcom_ice qcom_ice_resume
01 drivers/soc/qcom/qcom_ice qcom_ice_suspend
01 drivers/soc/qcom/qcom_ice qcom_ice_program_key
01 drivers/soc/qcom/qcom_ice qcom_ice_evict_key
04 drivers/usb/gadget/libcomposite configfs_composite_disconnect
04 drivers/usb/gadget/function/usb_f_uvc uvc_function_unbind
04 drivers/usb/gadget/function/usb_f_uac2 afunc_disable
04 drivers/usb/gadget/function/usb_f_hid hidg_unbind
04 drivers/usb/gadget/function/usb_f_rndis rndis_disable
07 drivers/gpu/drm/msm/msm msm_gem_prime_export
07 drivers/gpu/drm/msm/msm msm_gem_prime_import
07 drivers/gpu/drm/msm/msm msm_gem_dmabuf_release
08 drivers/soc/qcom/uke-cpucp-log uke_cpucp_log_receive
08 drivers/soc/qcom/uke-cpucp-log uke_cpucp_log_publish
SYMBOLS
for name in uvc uac2 hid rndis;do
    file=copy/kernel/drivers/usb/gadget/function/usb_f_$name.ko.zst
    mv "$file" withheld
    zstd -qdc -- withheld |sed "s/alias=usbfunc:$name/alias=badfunc:$name/" |zstd -q -c >"$file"
    refuse 04 "usbfunc:$name"
    mv withheld "$file"
done
for entry in '04 drivers/usb/dwc3/dwc3 __dwc3_set_mode' \
             '06 drivers/media/platform/qcom/iris/qcom-iris iris_vb2_buf_queue' \
             '05 sound/soc/qcom/qdsp6/q6apm-dai event_handler_compr';do
    read -r id path symbol <<<"$entry"
    file=copy/kernel/$path.ko.zst
    mv "$file" withheld
    cp copy/kernel/drivers/misc/fastrpc.ko.zst "$file"
    refuse "$id" "$symbol"
    mv withheld "$file"
done
sed -i '/ xiaomi_focus_event$/d' copy/System.map
refuse 14 xiaomi_focus_event
cp "$root/System.map" copy/System.map
file=copy/kernel/drivers/power/supply/qcom_battmgr.ko.zst
mv "$file" original
refuse 13 "$work/$file"
cp copy/kernel/drivers/misc/fastrpc.ko.zst "$file"
refuse 13 uke_oem_charge_pump_snapshot_show
[[ $negative_count == 71 ]]
printf 'PASS 14 package groups and %d negative checks on isolated copies\n' "$negative_count"
