#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root=$(realpath -e "$1")
assets=$(dirname "$(realpath -e "$0")")
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
disp=$root/drivers/gpu/drm/msm/dp/dp_display.c
card=$root/sound/soc/qcom/uke-audio-card.c
sed -n '/^static void msm_dp_display_set_detached(/,/^}/p; /^static irqreturn_t msm_dp_display_irq_handler(/,/^}/p' "$disp" > "$temp/extracted.inc"
sed -n '/^static int uke_dp_trigger(/,/^}/p' "$card" >> "$temp/extracted.inc"
grep -Fq 'hdmi->ops = &uke_dp_ops;' "$card"
awk '/^void msm_dp_display_unprepare\(/ { block=1 }
block && /msm_dp_display_set_detached\(dp, true\)/ { masked=1 }
block && /msm_dp_ctrl_off_link\(/ && masked { pass=1 }
block && /^}/ { block=0 }
END {exit !pass}' "$disp"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I "$temp" "$assets/irq-audio.c" -o "$temp/test"
"$temp/test"
bash "$assets/touch.sh" "$root"
sed -n '/^static int uke_eusb2_generic_mode(/,/^}/p' "$root/drivers/usb/phy/phy-msm-snps-eusb2-uke.c" > "$temp/mode.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I "$temp" "$assets/usb.c" -o "$temp/usb"
"$temp/usb"
grep -Fq "if (!graph || !ctx->data->uke_quad_inputs)" "$root/sound/soc/qcom/qdsp6/uke-speaker-quad-lpass.h"
sed -n '/^static int uke_quad_prepare(/,/^}/p; /^static void uke_quad_shutdown(/,/^}/p; /^static int uke_quad_hw_params(/,/^}/p; /^static int uke_quad_trigger(/,/^}/p' \
    "$root/sound/soc/qcom/qdsp6/uke-speaker-quad-lpass.h" > "$temp/surround.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I "$temp" "$assets/surround.c" -o "$temp/surround"
"$temp/surround"
