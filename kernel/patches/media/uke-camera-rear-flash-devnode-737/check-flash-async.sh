#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

here=$(dirname "$(realpath "$0")")
root=$(realpath "${1:-$here/after}")
temp=$(mktemp -d)
trap 'rm -r -- "$temp"' EXIT
config="$root/include/media/v4l2-flash-led-class.h"
flags="$root/include/media/v4l2-subdev.h"
core="$root/drivers/media/v4l2-core/v4l2-flash-led-class.c"
async="$root/drivers/media/v4l2-core/v4l2-async.c"
qcom="$root/drivers/leds/flash/leds-qcom-flash.c"

{
    rg '^#define[[:space:]]+V4L2_SUBDEV_FL_(HAS_DEVNODE|ASYNC_DEVNODE)[[:space:]]' "$flags"
    sed -n '/^struct v4l2_flash_config {/,/^};/p; /^struct v4l2_flash {/,/^};/p' "$config"
} > "$temp/flash-types.h"
sed -n '/^static int v4l2_async_match_notify(/,/^}/p' "$async" > "$temp/async-match.h"
{
    sed -n '/^static struct v4l2_flash \*__v4l2_flash_init(/,/^}/p; /^struct v4l2_flash \*v4l2_flash_.*init(/,/^}/p; /^void v4l2_flash_release(/,/^}/p' "$core"
    awk '
        /^qcom_flash_v4l2_init\(/ {
            if (++definitions == 2)
                sub("qcom_flash_v4l2_init", "qcom_flash_v4l2_init_disabled");
            print "static int";
            copying = 1;
        }
        copying {
            print;
            if ($0 == "}")
                copying = 0;
        }
        END { if (definitions != 2) exit 1; }
    ' "$qcom"
} > "$temp/flash-implementation.h"

"${CC:-gcc}" -std=gnu11 -g -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$temp" \
    "$here/flash-async-fixture.c" -o "$temp/flash-async-fixture"
"$temp/flash-async-fixture"
