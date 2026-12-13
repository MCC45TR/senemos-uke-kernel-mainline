#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the production reply and IRQ functions against a memory-backed queue.
set -Eeuo pipefail
[[ $# == 2 ]]
media=$1/drivers/media/platform/qcom
{
    sed -n '/^enum uke_eva_vpu5_reply_kind {/,/^struct uke_eva_vpu5 {/{ /^struct uke_eva_vpu5 {/!p; }
            /^struct uke_eva_vpu5 {/,/^};/p' "$media/uke-eva-vpu5.h"
    sed -n '/^#define EVA_HFI_/p
            /^static void eva_vpu5_finish_locked(/,/^int uke_eva_vpu5_init(/{ /^int uke_eva_vpu5_init(/!p; }
            /^static int eva_vpu5_reply_result(/,/^irqreturn_t uke_eva_vpu5_watchdog(/{ /^irqreturn_t uke_eva_vpu5_watchdog(/!p; }' \
        "$media/uke-eva-vpu5.c"
} > "$2/eva-under-test.h"
cp "$media/uke-eva-hfi.h" "$2/"
cp "$(dirname "$0")/eva-replies.c" "$2/eva.c"
