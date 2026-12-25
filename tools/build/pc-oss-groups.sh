#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the compiled interfaces in the installed module tree after RPM extraction.
# Passing this test does not establish hardware operation.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]]
root=$(realpath -e "$1")
[[ -s $root/config && -s $root/System.map && -d $root/kernel ]]
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
group=
fail() { printf 'OSS package check %s failed for %s\n' "$group" "$1" >&2;exit 1; }
begin() {
    group=$1
    shift
    local flag
    for flag;do grep -Fxq "CONFIG_$flag" "$root/config" || fail "$flag";done
}
passed() { printf 'OSS package check %s passed\n' "$group"; }
builtin_functions() {
    local symbol
    for symbol;do
        grep -Eq " [Tt] $symbol$" "$root/System.map" || fail "$symbol"
    done
}
module() {
    local path=$root/kernel/$1.ko.zst symbol
    shift
    [[ -f $path && -s $path && ! -L $path ]] || fail "$path"
    (( $# )) || return 0
    zstd -qdc -- "$path" >"$scratch/module.ko"
    readelf -sW "$scratch/module.ko" |awk '$4=="FUNC" && $7!="UND" {print $8}' >"$scratch/functions"
    for symbol;do grep -Fxq "$symbol" "$scratch/functions" || fail "$symbol";done
}
begin '01 storage' SCSI_UFSHCD=y SCSI_UFS_QCOM=m PHY_QCOM_QMP_UFS=m \
    SCSI_UFS_CRYPTO=y BLK_INLINE_ENCRYPTION=y QCOM_INLINE_CRYPTO_ENGINE=m
builtin_functions ufshcd_mcq_req_to_hwq ufshcd_mcq_memory_alloc
module drivers/ufs/host/ufs-qcom ufs_qcom_probe
module drivers/soc/qcom/qcom_ice qcom_ice_resume qcom_ice_suspend qcom_ice_program_key qcom_ice_evict_key
module drivers/phy/qualcomm/phy-qcom-qmp-ufs
module drivers/md/dm-default-key
module drivers/md/dm-snapshot
passed
begin '02 Wi-Fi' ATH11K=m ATH11K_AHB=m
module drivers/net/wireless/ath/ath11k/ath11k ath11k_wmi_twt_status_tlv
module drivers/net/wireless/ath/ath11k/ath11k_ahb
passed
begin '03 NPU and CDSP' QCOM_FASTRPC=m
module drivers/misc/fastrpc fastrpc_cb_probe fastrpc_rpmsg_probe fastrpc_internal_invoke
module drivers/remoteproc/qcom_q6v5_pas qcom_pas_probe
module drivers/media/platform/qcom/sm7675-eva
passed
begin '04 USB and controllers' USB_DWC3=m USB_DWC3_DUAL_ROLE=y USB_DWC3_QCOM=m NETFILTER_XT_MATCH_CONNBYTES=m \
    USB_ROLE_SWITCH=y USB_GADGET=y CONFIGFS_FS=y USB_LIBCOMPOSITE=m USB_CONFIGFS=m \
    USB_CONFIGFS_F_UVC=y USB_CONFIGFS_F_UAC2=y USB_CONFIGFS_F_HID=y USB_CONFIGFS_RNDIS=y \
    USB_F_UVC=m UVC_COMMON=m USB_F_UAC2=m USB_U_AUDIO=m USB_F_HID=m USB_F_RNDIS=m USB_U_ETHER=m
module drivers/usb/dwc3/dwc3 __dwc3_set_mode dwc3_usb_role_switch_get
module drivers/usb/dwc3/dwc3-qcom dwc3_qcom_probe
module drivers/usb/gadget/libcomposite gadget_dev_desc_UDC_store configfs_composite_bind \
    configfs_composite_unbind configfs_composite_disconnect usb_function_register usb_function_unregister
module drivers/media/common/uvc
module drivers/usb/gadget/function/u_audio g_audio_setup g_audio_cleanup
module drivers/usb/gadget/function/u_ether gether_connect gether_disconnect gether_cleanup
# usb_get_function_instance() requests each function by its usbfunc alias.
gadget_function() {
    local name=$1 prefix=$2
    module "drivers/usb/gadget/function/usb_f_$name" "${prefix}_bind" "${prefix}_unbind" \
        "${prefix}_set_alt" "${prefix}_disable" "${prefix}_setup"
    [[ $(modinfo -F alias "$scratch/module.ko") == "usbfunc:$name" ]] || fail "usbfunc:$name"
}
gadget_function uvc uvc_function
gadget_function uac2 afunc
gadget_function hid hidg
gadget_function rndis rndis
module drivers/usb/gadget/function/usb_f_midi
for item in microsoft nintendo playstation sony; do module "drivers/hid/hid-$item";done
module drivers/input/joystick/xpad
module drivers/input/joydev
module net/netfilter/xt_connbytes
passed
begin '05 audio' SND_SOC_QDSP6_APM=m SND_SOC_UKE=m SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC=y \
    SND_COMPRESS_OFFLOAD=m SND_SOC_QDSP6_APM_DAI=m SND_USB_AUDIO=m SND_USB_AUDIO_QMI=m \
    SND_SOC_USB=m SND_SOC_QDSP6_USB=m
module sound/core/snd-compress snd_compr_stop_error
module sound/soc/qcom/qdsp6/q6apm-dai event_handler_compr q6apm_dai_compr_trigger
module sound/soc/qcom/qdsp6/snd-q6apm audioreach_set_compr_media_format
# Module availability alone cannot qualify a USB route through the DSP.
module sound/usb/snd-usb-audio usb_audio_probe
module sound/usb/qcom/snd-usb-audio-qmi qc_usb_audio_offload_probe
module sound/soc/soc-usb snd_soc_usb_connect
module sound/soc/qcom/qdsp6/q6usb q6usb_component_probe
module sound/soc/qcom/uke-audio-card
module sound/soc/codecs/snd-soc-fs19xx fs19xx_i2c_probe
passed
begin '06 display' DRM_PANEL_XIAOMI_O82=m VIDEO_QCOM_IRIS=m
module drivers/gpu/drm/panel/panel-xiaomi-o82 o82_probe
module drivers/media/platform/qcom/iris/qcom-iris iris_vb2_buf_queue iris_vdec_qbuf iris_venc_qbuf iris_venc_s_selection iris_enum_frameintervals
module drivers/gpu/drm/msm/msm msm_dp_link_process_request uke_dp_stream_state_show
passed
begin '07 GPU' DRM_MSM=m
module drivers/gpu/drm/msm/msm adreno_gpu_init a6xx_gpu_busy msm_gem_free_object \
    msm_gem_prime_export msm_gem_prime_import msm_gem_dmabuf_release
modinfo -F parm "$root/kernel/drivers/gpu/drm/msm/msm.ko.zst" >"$scratch/params"
for param in uke_gem_large_folios uke_gem_wc_folios;do
    grep -q "^$param:" "$scratch/params" || fail "$param"
done
passed
begin '08 memory' QCOM_UKE_MEMLAT=y
builtin_functions uke_memlat_online uke_memlat_suspend uke_memlat_resume
module drivers/hwtracing/coresight/coresight-etm4x
module drivers/soc/qcom/uke-cpucp-log uke_cpucp_log_receive uke_cpucp_log_publish
passed
begin '09 thermal' QCOM_SPMI_ADC5_GEN3=m QCOM_SPMI_TEMP_ALARM=m
module drivers/iio/adc/qcom-spmi-adc5-gen3 adc5_gen3_do_conversion
passed
begin '10 touch and cover' TOUCHSCREEN_NT36532_UKE=m INPUT_QCOM_SMP2P_SWITCH=m
touch_driver=drivers/input/touchscreen/nt36532-uke/nt36532-uke-touch
module "$touch_driver" nvt_uke_game_mode nvt_uke_read_frame nvt_uke_decode
# The compiler can inline the reader into the shared IRQ and polling wrapper.
if grep -Fxq nvt_scan_contacts "$scratch/functions"; then
    for symbol in nvt_uke_pen_scan nvt_uke_pen_decode nvt_pressure_event nvt_button_filter game_mode_store; do
        grep -Fxq "$symbol" "$scratch/functions" || fail "$symbol"
    done
else
    grep -Fxq nvt_read_contacts "$scratch/functions" || fail nvt_read_contacts
fi
module drivers/input/misc/qcom-smp2p-switch smp2p_switch_probe
passed
begin '11 camera' RUST=y VIDEO_QCOM_CAMSS=y UKE_CAMERA_FLICKER=m
builtin_functions camss_probe ov08d10_probe ov13b10_probe
module drivers/media/common/uke-camera-flicker-core uke_flicker_discontinuity uke_flicker_receive
module drivers/media/v4l2-core/v4l2-flash-led-class
passed
begin '12 sleep' SUSPEND=y PM_SLEEP=y QCOM_STATS=m
module drivers/soc/qcom/qcom_stats qcom_soc_sleep_stats_show qcom_subsystem_sleep_stats_show
module drivers/soc/qcom/qcom_imem_boot_stats
passed
begin '13 charging' BATTERY_QCOM_BATTMGR=m BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS=y
module drivers/power/supply/qcom_battmgr uke_oem_charge_pump_snapshot_show uke_oem_fg1_snapshot_show
passed
begin '14 Focus Pen' HID_XIAOMI=y HID_NANOSIC_UKE=m
builtin_functions xiaomi_probe xiaomi_focus_event xiaomi_focus_open xiaomi_focus_close
module drivers/hid/hid-nanosic-uke
passed
