#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
kernel=$(realpath -e "$1")
testdir=$kernel/native-profile/tests
assets=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
awk '/^#include <linux\// {next} /^static int smp2p_switch_probe\(/ {exit} {print}' \
    "$kernel/drivers/input/misc/qcom-smp2p-switch.c" > callbacks.h
sed '/^    ++gpio_sleeps;$/a\    if (publish_during_sample) { publish_during_sample=false; closed_level=target_closed; open_level=!target_closed; }' \
    "$testdir/hall-initial-gpio-provider.h" > provider.h
sed -e '/^static bool open_level/a static bool switch_mid_read, target_closed, publish_during_sample;' \
    -e '/^    \*state = irq == 10/a\    if (irq==10 \&\& switch_mid_read) { switch_mid_read=false; closed_level=target_closed; open_level=!target_closed; }' \
    -e '/^#include "callbacks.h"$/i #include "provider.h"' -e '$i\    return 0;' \
    "$testdir/hall-startup.c" > legacy-hall.c
sed 's/^int main(void)$/static int original_gpio_main(void)/' "$testdir/hall-initial-gpio.c" > hall.c
cat "$assets/hall.inc" >> hall.c
for gpio in 1 0; do
    "${CC:-gcc}" -std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG -DCONFIG_GPIOLIB="$gpio" \
        -fsanitize="${SANITIZE:-undefined}" -fno-sanitize-recover=all hall.c -o test
    ./test
done
