#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(dirname "$(realpath "$0")")
root=$(realpath "$1")
shift
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{driver.inc,test}; rmdir "$tmp"' EXIT
cd "$root"
src=drivers/video/backlight
panel=drivers/gpu/drm/panel/panel-xiaomi-o82.c
git apply --reverse --check "$here/fade.patch"
awk '/^static void o82_first_frame\(/{active=1}
     active && /ret = o82_esd_before_light/{checked=NR}
     active && /ktz8866_uke_panel_power.*true/{lit=NR;active=0}
     /ktz8866_uke_panel_power.*false/{dim=NR}
     END {exit !(checked && checked < lit && lit < dim)}' "$panel"
sed -n '/^#define DEFAULT_BRIGHTNESS/,/^struct ktz8866 {/{p;}
 /^struct ktz8866 {/,/^};/{ /^struct ktz8866 {/!p; }
 /^static int ktz8866_write(/,/^}/p
 /^static int ktz8866_update_bits(/,/^}/p
 /^#define KTZ8866_RAMP_LINEAR/p
 /^static ssize_t uke_wake_curve_store(/,/^}/p
 /^static ssize_t uke_fade_ms_store(/,/^}/p
 /^struct ktz8866_state {/,/^static const struct backlight_ops ktz8866_uke_backlight_ops/{ /^static const struct backlight_ops/!p; }' "$src/ktz8866.c" >"$tmp/driver.inc"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I"$tmp" -I"$src" "$here/fixture.c" "$@" -o "$tmp/test"
"${RUNNER:-env}" "$tmp/test"
