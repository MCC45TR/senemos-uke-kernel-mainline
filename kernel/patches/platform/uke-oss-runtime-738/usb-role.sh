#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 2 ]]
driver=$1/drivers/usb/dwc3
{
    sed -n '/^static enum usb_role dwc3_usb_role_switch_get(/,/^}/p' "$driver/drd.c"
    sed -n '/^static int dwc3_uke_set_phy_mode(/,/^}/p
            /^static enum usb_role dwc3_uke_usb_role(/,/^}/p
            /^static void __dwc3_set_mode(/,/^}/p' "$driver/core.c"
} >"$2/usb-under-test.h"
cp "$(dirname "$0")/usb-role.c" "$2/usb.c"
