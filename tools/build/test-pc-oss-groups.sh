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
refuse() {
    if bash "$here/pc-oss-groups.sh" copy >negative 2>&1;then
        echo "Unexpected success for group $1" >&2;exit 1
    fi
    grep -Fq "OSS package check $1 " negative
    grep -Fq "failed for $2" negative
}
number=0
for option in SCSI_UFS_QCOM ATH11K QCOM_FASTRPC USB_DWC3_QCOM SND_SOC_UKE \
        DRM_PANEL_XIAOMI_O82 DRM_MSM QCOM_UKE_MEMLAT QCOM_SPMI_ADC5_GEN3 \
        TOUCHSCREEN_NT36532_UKE UKE_CAMERA_FLICKER SUSPEND BATTERY_QCOM_BATTMGR HID_XIAOMI;do
    ((++number))
    sed "/^CONFIG_$option=/d" "$root/config" >copy/config
    refuse "$(printf '%02d' "$number")" "$option="
done
cp "$root/config" copy/config
# The signed 7.3.8-35 package has eight more modules than the inherited
# list checked by deploy-control. Exercise the loss of each one in turn.
while read -r id path;do
    file=copy/kernel/$path.ko.zst
    mv "$file" withheld
    refuse "$id" "$work/$file"
    mv withheld "$file"
done <<'CASES'
01 drivers/md/dm-default-key
01 drivers/md/dm-snapshot
04 drivers/usb/gadget/function/usb_f_midi
08 drivers/hwtracing/coresight/coresight-etm4x
08 drivers/soc/qcom/uke-cpucp-log
11 drivers/media/common/uke-camera-flicker-core
11 drivers/media/v4l2-core/v4l2-flash-led-class
12 drivers/soc/qcom/qcom_imem_boot_stats
CASES
sed -i '/ xiaomi_focus_event$/d' copy/System.map
refuse 14 xiaomi_focus_event
cp "$root/System.map" copy/System.map
file=copy/kernel/drivers/power/supply/qcom_battmgr.ko.zst
mv "$file" original
refuse 13 "$work/$file"
cp copy/kernel/drivers/misc/fastrpc.ko.zst "$file"
refuse 13 uke_oem_charge_pump_snapshot_show
echo 'PASS 14 package groups and 25 negative checks on isolated copies'
