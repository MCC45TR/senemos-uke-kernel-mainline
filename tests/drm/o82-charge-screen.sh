#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
kernel=${1:?Pass the prepared kernel}
here=$(cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

copy_function() {
    awk -v marker="$2" '
        index($0, marker) == 1 { keep = 1; ++start }
        keep { print }
        keep && /^}/ { keep = 0; ++end }
        END { if (start != 1 || end != 1) exit 1 }
    ' "$1"
}

panel="$kernel/drivers/gpu/drm/panel/panel-xiaomi-o82.c"
battery="$kernel/drivers/power/supply/qcom_battmgr.c"
sed '/^#include /d' "$kernel/include/drm/uke-o82-charge-screen.h" > "$work/charge-screen.h"
sed '/^#include /d' "$kernel/drivers/gpu/drm/uke-o82-charge-screen.c" > "$work/provider.inc"
{
    copy_function "$panel" 'static bool o82_is_charge_screen('
    copy_function "$panel" 'static void o82_set_charge_screen('
    copy_function "$panel" 'static void o82_begin_remove('
} > "$work/panel.inc"
copy_function "$battery" 'static int qcom_battmgr_uke_charge_screen_changed(' > "$work/battery.inc"

copy_function "$panel" 'static void o82_first_frame(' | awk '
    /ret = backlight_enable/ { enable = NR }
    /brightness = backlight_get_brightness/ { checked = NR }
    /o82_set_charge_screen\(ctx, UKE_O82_CHARGE_SCREEN_UNBLANK\)/ { unblank = NR }
    /^failed:/ { failure = NR }
    /o82_set_charge_screen\(ctx, UKE_O82_CHARGE_SCREEN_UNKNOWN\)/ { unknown = NR }
    END { exit !(enable && checked > enable && unblank > checked && failure > unblank && unknown > failure) }
'
copy_function "$panel" 'static void o82_disable_locked(' | awk '
    /ret = backlight_disable/ { off = NR }
    /o82_set_charge_screen\(ctx, ret \? UKE_O82_CHARGE_SCREEN_UNKNOWN/ { refused = NR }
    /UKE_O82_CHARGE_SCREEN_BLANK\);/ { blank = NR }
    END { exit !(off && refused > off && blank > refused) }
'
grep -Fqx 'drm-$(CONFIG_DRM_PANEL) += uke-o82-charge-screen.o' "$kernel/drivers/gpu/drm/Makefile"

flags=(-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -I"$work")
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all)
fi
"${CC:-cc}" "${flags[@]}" "$here/o82-charge-screen.c" -o "$work/charge-screen"
"$work/charge-screen"
