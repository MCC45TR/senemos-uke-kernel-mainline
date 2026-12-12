#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Run from the kernel checkout on the build PC. Pipe the emitted Bash script to
# the approved device. The default script has no firmware property transactions.
# This is an inventory test. It does not qualify operation of any peripheral.
set -euo pipefail
export LC_ALL=C
dir=$(cd -- "$(dirname "$0")" && pwd)
assets="$dir/../../kernel/configs/oss-738"

emit() {
    local profile=$1 release=$2
    [[ $profile == parent || $profile == candidate ]]
    [[ $release =~ ^7[.]3[.]8-[1-9][0-9]*-unstable$ ]]
    (cd "$assets"; sha256sum --quiet --strict -c SHA256SUMS)
    printf 'profile=%q\nrelease=%q\n' "$profile" "$release"
    printf 'options=(\n'
    if [[ $profile == candidate ]]; then cat "$assets/controllers.config"; fi
    cat <<'BASE'
CONFIG_SCSI_UFS_QCOM=m
CONFIG_ATH11K_AHB=m
CONFIG_QCOM_FASTRPC=m
CONFIG_USB_DWC3_QCOM=m
CONFIG_SND_SOC_UKE=m
CONFIG_DRM_PANEL_XIAOMI_O82=m
CONFIG_DRM_MSM=m
CONFIG_QCOM_UKE_MEMLAT=y
CONFIG_QCOM_SPMI_ADC5_GEN3=m
CONFIG_TOUCHSCREEN_NT36532_UKE=m
CONFIG_INPUT_QCOM_SMP2P_SWITCH=m
CONFIG_UKE_CAMERA_FLICKER=m
CONFIG_VIDEO_QCOM_CAMSS=y
CONFIG_QCOM_STATS=m
CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=y
)
modules=(
BASE
    if [[ $profile == candidate ]]; then cat "$assets/modules.list"; fi
    echo ')'
    cat "$dir/device.inc"
}

case ${1:-} in
    emit) [[ $# == 3 ]]; emit "$2" "$3" ;;
    *) echo 'Use emit parent|candidate EXPECTED_KERNEL_RELEASE' >&2; exit 2 ;;
esac
