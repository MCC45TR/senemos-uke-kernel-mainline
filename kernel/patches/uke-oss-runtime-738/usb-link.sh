#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 2 ]]
driver=$1/drivers/usb/dwc3
grep -Fxq 'module_param(uke_ss_link_pm, bool, 0444);' "$driver/gadget.c"
grep -Fxq 'static bool uke_ss_link_pm;' "$driver/gadget.c"
sed -n '/^static void dwc3_gadget_conndone_interrupt(/,/^}/p' "$driver/gadget.c" |
    grep -Fxq $'\tdwc3_uke_configure_link_pm(dwc, speed, lanes);'
{
    grep -E '^#define (DWC3_DSTS_(SUPER|HIGH|FULL)SPEED(_PLUS)?|DWC3_DCTL(_INITU[12]ENA)?)[[:space:]]' "$driver/core.h"
    grep -E '^#define DWC3_DEFAULT_U[12]_DEV_EXIT_LAT[[:space:]]' "$driver/gadget.h"
    sed -n '/^static bool uke_ss_link_pm;$/p
            /^static void dwc3_uke_configure_link_pm(/,/^}/p
            /^static void dwc3_gadget_config_params(/,/^}/p' "$driver/gadget.c"
    sed -n '/^static int dwc3_ep0_handle_u[12](/,/^}/p' "$driver/ep0.c"
} >"$2/usb-link-under-test.h"
cp "$(dirname "$0")/usb-link.c" "$2/"
