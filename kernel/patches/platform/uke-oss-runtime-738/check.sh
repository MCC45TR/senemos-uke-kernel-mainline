#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
root=$(realpath -e -- "$1")
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
function check_source() {
    "${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
        -fno-sanitize-recover=all "$tmp/$1.c" "${@:2}" -o "$tmp/$1"
    "$tmp/$1"
}
ufs="$root/drivers/ufs/core/ufshcd.c"
sed -n '/^static void ufshcd_lu_init(/,/^}/p' "$ufs" >"$tmp/ufs-lu-under-test.h"
sed -n '/^static inline enum upiu_response_transaction$/,/^}/p' "$ufs" >"$tmp/ufs-rsp-under-test.h"
awk '/^\tcase OCS_MISMATCH_RESP_UPIU_SIZE:/ {keep=1}
     keep {print}
     keep && /^\t\tfallthrough;$/ {keep=0; n++}
     END {if(n!=1)exit 1}' "$ufs" >"$tmp/ufs-ocs-under-test.h"
cp -- ufs-lu.c "$tmp/"
check_source ufs-lu
{
    cat dp.h
    sed -n '/^static ssize_t uke_dp_stream_state_show(/,/^}/p' "$root/drivers/gpu/drm/msm/dp/dp_display.c"
    cat dp.inc
} > "$tmp/dp.c"
bash dp-hdr.sh "$root" "$tmp"
cp -- dp-hdr.c "$tmp/"
check_source dp "$tmp/dp-hdr.c"
{
    sed -n -e '/^static void msm_dp_display_handle_plugged_change(/,/^}/p' \
        -e '/^bool msm_dp_display_is_plugged(/,/^}/p' \
        -e '/^static void msm_dp_display_audio_notify_disable(/,/^}/p' \
        "$root/drivers/gpu/drm/msm/dp/dp_display.c"
} > "$tmp/dp-jack-under-test.h"
cp -- dp-jack.c "$tmp/"
check_source dp-jack
bash dp-status.sh "$root" "$tmp"
cp -- dp-status.c "$tmp/"
check_source dp-status
sed -n '/^static bool dpu_crtc_get_scanout_position(/,/^}/p' \
    "$root/drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c" >"$tmp/scanout-under-test.h"
cp -- dpu-scanout.c "$tmp/"
check_source dpu-scanout
{
    cat gem.h
    awk '/^static (void|int|struct page \*\*) ?(sync_for_device|sync_for_cpu|get_pages|put_pages)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if (n!=4) exit 1}' "$root/drivers/gpu/drm/msm/msm_gem.c"
    cat gem.inc
} > "$tmp/gem.c"
check_source gem
bash prime.sh "$root" "$tmp"
check_source prime
bash eva-replies.sh "$root" "$tmp"
check_source eva
bash usb-role.sh "$root" "$tmp"
check_source usb
bash usb-link.sh "$root" "$tmp"
check_source usb-link
bash drain.sh "$root" "$tmp"
check_source drain
bash iris-check.sh "$root" "$tmp"
check_source iris-queue
check_source iris-geometry
# Extend the pinned provider fixture in a temporary tree. The original
# exercises the parent implementation during native-profile preparation.
fixture=native-profile/tests/memlat-lifecycle-contract.sh
(cd "$root"; sha256sum --quiet --strict -c "$OLDPWD/fixture.sha256")
mkdir -p "$tmp"/{tests,src/power}
cp -- "$root"/drivers/soc/qcom/uke-memlat-policy.h "$tmp/src/power/"
awk '
    /^static bool cancel_delayed_work_sync\(/ {
        while ((getline s < "hotplug.inc") > 0) print s
        hotplug++; next
    }
    /puts\("Actual Uke MEMLAT:/ {
        while ((getline s < "interleave.inc") > 0) print s
        cases++
    }
    {print}
    END {if(hotplug!=1 || cases!=1)exit 1}
' "$root/$fixture" > "$tmp/tests/lifecycle.sh"
UKE_MEMLAT_SOURCE="$root/drivers/soc/qcom/uke-memlat.c" SANITIZE="${MEMLAT_SANITIZE:-1}" \
    CC="${CC:-gcc}" bash "$tmp/tests/lifecycle.sh"
{
    cat adc.h
    awk '/^static int adc5_gen3_(read_voltage_data|recover_eoc|do_conversion)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if(n!=3) exit 1}' "$root/drivers/iio/adc/qcom-spmi-adc5-gen3.c"
    cat adc.inc
} > "$tmp/adc.c"
check_source adc
touch="$root/drivers/input/touchscreen/nt36532-uke"
sed -n '/^int nvt_uke_decode(/,/^int nvt_uke_watchdog(/{ /^int nvt_uke_watchdog(/!p; }' \
    "$touch/nt36532-uke-protocol.c" >"$tmp/decode.inc"
sed -n '/^static void nvt_read_contacts(/,/^static void nvt_poll_worker(/{ /^static void nvt_poll_worker(/!p; }' \
    "$touch/nt36532-uke-spi.c" >"$tmp/read-scan.inc"
sed -e '/^struct nvt_uke_touch {/a unsigned contacts_active; bool candidate_valid;' \
    -e 's/unsigned int last_progress, frame_counter/unsigned long last_progress; unsigned int frame_counter/' \
    -e 's/(void)t; released++;/t->contacts_active = 0; t->candidate_valid = false; released++;/' \
    -e '/^#define time_after_eq/c #define time_after_eq(a, b) ((long)((a) - (b)) >= 0)' \
    -e '/puts("NT36532 checksum/r touch.inc' \
    "$root/native-generated/uke-detach-738/touch.c" >"$tmp/touch.c"
check_source touch
bash ./test-flicker.sh "$root"
{
    cat stats.h
    sed -n '/^static int qcom_print_stats(/,/^static void qcom_ddr_stats_print(/{ /^static void qcom_ddr_stats_print(/!p; }' \
        "$root/drivers/soc/qcom/qcom_stats.c"
    cat stats.inc
} > "$tmp/stats.c"
check_source stats
batt="$root/drivers/power/supply/qcom_battmgr.c"
{
    cat charge.h
    grep -E '^#define (BATTMGR_(BAT|USB|WLS)_PROPERTY_GET|BATT_(STATUS|HEALTH)|USB_ONLINE|UKE_USB_REAL_TYPE|WLS_ONLINE|UKE_BATT_FCC_WIRE)[[:space:]]' "$batt"
    sed -n '/^enum uke_xm_status_property {/,/^};/p; /^struct qcom_battmgr_property_request {/,/^};/p' "$batt"
    sed -n '/^enum qcom_battmgr_uke_observation_kind {/,/^struct qcom_battmgr_uke_observation {/{ /^struct qcom_battmgr_uke_observation {/!p; }' "$batt"
    cat charge-stub.inc
    sed -n '/^static bool qcom_battmgr_uke_can_publish(.*)$/,/^}/p' "$batt"
    sed -n '/^static struct qcom_battmgr_uke_observation$/,/^}/p; /^static int qcom_battmgr_uke_observation_check(/,/^}/p' "$batt"
    sed -n '/^struct qcom_battmgr_uke_observation_send {/,/^};/p; /^static int qcom_battmgr_uke_observation_validate_send(/,/^}/p' "$batt"
    echo 'static bool'
    sed -n '/^qcom_battmgr_uke_observation_request_valid(/,/^}/p' "$batt"
    cat charge-read.inc
    sed -n '/^static int qcom_battmgr_uke_status_read(/,/^}/p; /^static ssize_t uke_snapshot_show(/,/^}/p' "$batt"
    cat charge.inc
} > "$tmp/charge.c"
check_source charge
{
    cat pen.h
    sed -n '/^#define XIAOMI_FOCUS_VENDOR/,/^static const struct hid_device_id xiaomi_devices/{ /^static const struct hid_device_id xiaomi_devices/!p; }' \
        "$root/drivers/hid/hid-xiaomi.c"
    cat pen.inc
} > "$tmp/pen.c"
check_source pen
{
    cp -- charger-state.inc "$tmp/"
    sed -n '/^static void nvt_apply_charger(/,/^}/p' "$touch/nt36532-uke-spi.c" >"$tmp/charger-under-test.h"
    cat game.h
    sed -n '/^struct nvt_uke_io {/,/^};/p' "$touch/nt36532-uke-protocol.h"
    awk '/^(static )?int nvt_uke_(guard|read|write|wait|custom|boolean|charger|game_mode)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if(n!=8) exit 1}' "$touch/nt36532-uke-protocol.c"
    cat game.inc
} > "$tmp/game.c"
check_source game
bash ./test-hall.sh "$root"

camss="$root/drivers/media/platform/qcom/camss"
{
    sed -n '/^#define V4L2_EVENT_CAMSS_IPP_TIMING/,/^};/p' "$root/include/uapi/linux/qcom-camss-config.h"
    sed -n '/^#define CSID_860_IPP_\(SOF\|EOF\)/p; /^static u64 csid_7675_tick(/,/^}/p; /^void csid_7675_ipp_timing(/,/^}/p' "$camss/camss-csid-gen3.c"
    sed -n '/^struct camss_pix_fh {/,/^};/p; /^static int camss_timing_add(/,/^void camss_video_ipp_done(/p; /^void camss_video_ipp_done(/,/^}/ { /^void camss_video_ipp_done(/!p; }' "$camss/camss-video.c"
} > "$tmp/ipp-under-test.h"
cp ipp-timing.c "$tmp/"
check_source ipp-timing
