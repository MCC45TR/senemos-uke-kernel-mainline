#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Extract the DRM helpers and the exact MSM functions compiled by this package.
set -Eeuo pipefail
[[ $# == 2 ]]
function extract_dp_status() {
    local drm="$1/include/drm/display" dp="$1/drivers/gpu/drm/msm/dp"
    local regs='MAX_SUPPORTED_RATES|DPCD_REV|RECEIVER_CAP_SIZE|EDP_CONFIGURATION_CAP'
    regs+='|LTTPR_COMMON_CAP_SIZE|LINK_STATUS_SIZE|SINK_COUNT|GET_SINK_COUNT'
    regs+='|AUTOMATED_TEST_REQUEST|DEVICE_SERVICE_IRQ_VECTOR|LANE0_1_STATUS'
    regs+='|LANE_ALIGN_STATUS_UPDATED|DOWNSTREAM_PORT_STATUS_CHANGED|LINK_STATUS_UPDATED'
    regs+='|PSR_(ERROR_STATUS|ESI|CAPS_CHANGE|LINK_CRC_ERROR|RFB_STORAGE_ERROR|VSC_SDP_UNCORRECTABLE_ERROR)'
    regs+='|TEST_(REQUEST|LINK_[A-Z_]+|ACK|NAK|EDID_CHECKSUM_WRITE)'
    {
        grep -E "^#[[:blank:]]*define[[:blank:]]+DP_($regs)[([:blank:]]" "$drm/drm_dp.h"
        awk '/^#define DS_PORT_STATUS_CHANGED / { show = 1 }
             /^struct msm_dp_link \{/ { link = 1 }
             show { print }
             link && /^};/ { exit }' "$dp/dp_link.h"
        sed -n '/^struct msm_dp_link_request {/,/^};/p; /^struct msm_dp_link_private {/,/^};/p' "$dp/dp_link.c"
    } > "$2/dp-types.h"
    {
        sed -n -e '/^static inline ssize_t drm_dp_dpcd_readb(/,/^}/p' \
            -e '/^static inline int drm_dp_dpcd_read_data(/,/^}/p' \
            -e '/^static inline int drm_dp_dpcd_read_byte(/,/^}/p' "$drm/drm_dp_helper.h"
        sed -n -e '/^int drm_dp_dpcd_read_link_status(/,/^}/p' \
            -e '/^int drm_dp_read_sink_count(/,/^}/p' "$1/drivers/gpu/drm/display/drm_dp_helper.c"
    } > "$2/dp-aux.h"
    sed -n -e "/^static bool msm_dp_display_uses_idle_aux(/,/^}/p" \
        -e "/^static bool msm_dp_use_sst_status(/,/^}/p" "$dp/dp_display.c" > "$2/dp-sst.h"
    sed -n -e '/^static bool msm_dp_link_is_video_audio_test_requested(/,/^}/p' \
        -e '/^static int msm_dp_link_parse_request(/,/^}/p' \
        -e '/^static int msm_dp_link_parse_sink_status_field(/,/^}/p' \
        -e '/^static bool msm_dp_link_read_psr_error_status(/,/^}/p' \
        -e '/^static bool msm_dp_link_psr_capability_changed(/,/^}/p' \
        -e '/^static u8 get_link_status(/,/^}/p' \
        -e '/^static int msm_dp_link_process_link_status_update(/,/^}/p' \
        -e '/^static int msm_dp_link_process_ds_port_status_change(/,/^}/p' \
        -e '/^static bool msm_dp_link_is_video_pattern_requested(/,/^}/p' \
        -e '/^static bool msm_dp_link_is_audio_pattern_requested(/,/^}/p' \
        -e '/^static void msm_dp_link_reset_data(/,/^}/p' \
        -e '/^int msm_dp_link_process_request(/,/^}/p' \
        "$dp/dp_link.c" > "$2/dp-status-under-test.h"
}
extract_dp_status "$1" "$2"
