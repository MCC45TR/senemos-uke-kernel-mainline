#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

dp=$1/drivers/gpu/drm/msm/dp
body() {
    awk -v name="$2" '
        $0 ~ "^[[:alnum:]_ ].* " name "\\(" { found=1 }
        found { print }
        found && /^}/ { complete=1; exit }
        END { if (!complete) exit 1 }
    ' "$dp/$1"
}
order() {
    local code=$1 previous=0 token line
    shift
    for token do
        line=$(awk -v token="$token" 'index($0, token) { print NR; exit }' <<< "$code")
        [[ $line =~ ^[0-9]+$ && $line -gt $previous ]] || {
            printf 'Missing or out of order: %s\n' "$token" >&2
            return 1
        }
        previous=$line
    done
}

order "$(body dp_ctrl.c msm_dp_ctrl_on_link)" \
    'msm_dp_ctrl_start_mainlink(ctrl, panel)' \
    'msm_dp_ctrl_mst_fec_prepare(ctrl, mst_fec_cap)' \
    'msm_dp_ctrl_setup_main_link(ctrl, panel'
stream=$(body dp_ctrl.c msm_dp_ctrl_on_stream)
order "$stream" \
    'mst_fec_cap && !ctrl->mst_fec_prepared' \
    'msm_dp_ctrl_config_msa(ctrl, panel' \
    'msm_dp_ctrl_mst_send_act(msm_dp_ctrl, panel)' \
    'msm_dp_ctrl_mst_fec_enable(ctrl)'
[[ $stream != *msm_dp_ctrl_mst_fec_prepare* ]]
order "$(body dp_ctrl.c msm_dp_ctrl_mst_fec_prepare)" \
    'DP_FEC_CONFIGURATION, config' 'DP_FEC_CONFIGURATION, &status' 'DP_FEC_STATUS'
order "$(body dp_display.c msm_dp_display_prepare_link)" \
    'stream_link_attempted = true' 'msm_dp_ctrl_on_link(dp->ctrl, dp->panel, mst_fec_cap)' \
    'msm_dp_ctrl_prepare_stream_on' 'msm_dp_display_unprepare'
order "$(body dp_mst_drm.c msm_dp_mst_stream_enable)" \
    'msm_dp_display_prepare_link(dp_display, conn_state->fec)' \
    'drm_dp_add_payload_part1' 'msm_dp_display_enable_helper' \
    'drm_dp_check_act_status' 'msm_dp_mst_decoder_enable' 'drm_dp_add_payload_part2' \
    'msm_dp_display_atomic_post_disable_helper' 'msm_dp_mst_decoder_release' \
    'msm_dp_display_unprepare'
printf 'MST FEC preparation, decoder activation and rollback order verified\n'
