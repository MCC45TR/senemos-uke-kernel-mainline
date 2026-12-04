#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
source=$1
fixture=$2
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
awk '/^#define (FLASH_STS_.*OTST|FLASH_TOTAL_CURRENT_MAX_UA|OTST[0-9_]|FLASH_IRES_UA|TORCH_IRES_UA|UA_PER_MA|FLASH_4CH_REVISION_V0P1|FLASH_STROBE_|FLASH_HW_STROBE_TRIGGER_SEL_BIT|SW_STROBE_VAL|HW_STROBE_VAL|STROBE_LEVEL_TRIGGER_VAL|STROBE_ACTIVE_HIGH_VAL)[[:alnum:]_]*[[:space:]]/ {print}' "$source" >"$out/production-extract.h"
awk '
    /^static int (update_allowed_flash_current|set_flash_strobe|qcom_flash_strobe_get|qcom_flash_disable_output|qcom_flash_strobe_set|qcom_flash_led_brightness_set)\(/ {inside=1}
    inside {print}
    inside && /^}/ {inside=0; print ""}
' "$source" >>"$out/production-extract.h"
cp "$fixture" "$out/model.c"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -o "$out/check" "$out/model.c"
(cd "$out"; ulimit -c 0; stdbuf -oL ./check)
