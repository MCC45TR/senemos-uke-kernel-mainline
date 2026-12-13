#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$1/drivers/media/platform/qcom/iris
work=$2
cp -- iris-queue.c iris-geometry.c "$work/"
sed -n '/^struct iris_hfi_rect_desc {/,/^};/p' "$src/iris_utils.h" >"$work/iris-rect.h"
{
    sed -n '/^void iris_helper_buffers_done(/,/^}/p' "$src/iris_utils.c"
    sed -n '/^void iris_vb2_buf_queue(/,/^}/p' "$src/iris_vb2.c"
} >"$work/iris-queue-under-test.h"
{
    sed -n '/^enum iris_fmt_type_/,/^};/p' "$src/iris_instance.h"
    sed -n '/^#define NUM_MBS_PER_FRAME/,+1p' "$src/iris_utils.h"
    sed -n '/^#define IRIS_ENC_RAW_.*_ALIGN/p' "$src/iris_venc.h"
    sed -n '/^#define SM7675_CAPS/,/^#undef SM7675_CAPS/p; /^static .*sm7675_get_inst_caps(/,/^}/p' "$src/iris_platform_sm7675.h"
    sed -n '/^bool iris_fmt_is_10bit(/,/^}/p; /^const .*iris_get_inst_caps(/,/^}/p' "$src/iris_utils.c"
    sed -n '/^int iris_get_mbpf(/,/^}/p; /^int iris_check_inst_mbps(/,/^}/p' "$src/iris_utils.c"
    sed -n '/^static int iris_check_inst_mbpf(/,/^}/p; /^static int iris_check_resolution_supported(/,/^}/p' "$src/iris_vb2.c"
    sed -n '/^static const u32 iris_venc_formats_cap\[\]/,/^int iris_venc_subscribe_event(/{ /^int iris_venc_subscribe_event(/!p; }
            /^static int iris_venc_set_visible_crop(/,/^}/p; /^int iris_venc_s_selection(/,/^}/p; /^static int iris_venc_validate_bit_depth(/,/^}/p' "$src/iris_venc.c"
    sed -n '/^static int iris_enum_frameintervals(/,/^}/p; /^static int iris_[gs]_selection(/,/^}/p' "$src/iris_vidc.c"
    sed -n '/^static int iris_hfi_gen2_set_crop_offsets(/,/^}/p' "$src/iris_hfi_gen2_command.c"
} >"$work/iris-geometry-under-test.h"
