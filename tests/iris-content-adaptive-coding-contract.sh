#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

source_file=${1:?Supply the prepared iris_ctrls.c}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>

typedef uint32_t u32;
#define CAP_FLAG_CLIENT_SET (1 << 4)
#define V4L2_PIX_FMT_H264 1
#define V4L2_PIX_FMT_HEVC 2
#define V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE 3
#define V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE 4
#define V4L2_MPEG_VIDEO_H264_HIERARCHICAL_CODING_P 1
#define V4L2_MPEG_VIDEO_HEVC_HIERARCHICAL_CODING_P 1
#define HFI_RC_VBR_CFR 0
#define HFI_RC_CBR_CFR 1

enum {
    CONTENT_ADAPTIVE_CODING,
    LAYER_ENABLE,
    LAYER_COUNT_H264,
    LAYER_TYPE_H264,
    LAYER_COUNT_HEVC,
    LAYER_TYPE_HEVC,
    CAP_COUNT,
};
struct platform_inst_fw_cap { unsigned int value, flags; };
struct iris_inst {
    struct platform_inst_fw_cap fw_caps[CAP_COUNT];
    u32 codec, hfi_rc_type;
    unsigned int writes, payload;
    int queue_error;
};

static int iris_set_u32(struct iris_inst *inst, int cap)
{
    assert(cap == CONTENT_ADAPTIVE_CODING);
    inst->writes++;
    inst->payload = inst->fw_caps[cap].value;
    return inst->queue_error;
}
C

awk '
    /^static int iris_set_content_adaptive_coding\(/ { capture=1 }
    capture { print }
    capture && /^}/ { done=1; exit }
    END { if (!done) exit 1 }
' "$source_file" >> "$work/check.c"

cat >> "$work/check.c" <<'C'
int main(void)
{
    const u32 capture = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    const u32 output = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    struct iris_inst inst = { .codec = V4L2_PIX_FMT_H264, .hfi_rc_type = HFI_RC_VBR_CFR };
    struct platform_inst_fw_cap *caps = inst.fw_caps;
    struct platform_inst_fw_cap *cac = &caps[CONTENT_ADAPTIVE_CODING];

    assert(iris_set_content_adaptive_coding(&inst, capture) == 0 && inst.writes == 0);
    cac->flags = CAP_FLAG_CLIENT_SET;
    cac->value = 1;
    assert(iris_set_content_adaptive_coding(&inst, output) == 0 && inst.writes == 0);
    assert(iris_set_content_adaptive_coding(&inst, capture) == 0 && inst.writes == 1);
    assert(inst.payload == 1);

    caps[LAYER_ENABLE].value = 1;
    caps[LAYER_COUNT_H264].value = 2;
    caps[LAYER_TYPE_H264].value = V4L2_MPEG_VIDEO_H264_HIERARCHICAL_CODING_P;
    assert(iris_set_content_adaptive_coding(&inst, capture) == -EINVAL && inst.writes == 1);

    inst.codec = V4L2_PIX_FMT_HEVC;
    caps[LAYER_COUNT_HEVC].value = 2;
    caps[LAYER_TYPE_HEVC].value = V4L2_MPEG_VIDEO_HEVC_HIERARCHICAL_CODING_P;
    assert(iris_set_content_adaptive_coding(&inst, capture) == -EINVAL && inst.writes == 1);
    caps[LAYER_COUNT_HEVC].value = 0;
    assert(iris_set_content_adaptive_coding(&inst, capture) == 0 && inst.writes == 2);

    inst.hfi_rc_type = HFI_RC_CBR_CFR;
    assert(iris_set_content_adaptive_coding(&inst, capture) == -EINVAL && inst.writes == 2);
    cac->value = 0;
    assert(iris_set_content_adaptive_coding(&inst, capture) == 0 && inst.writes == 2);
    inst.hfi_rc_type = HFI_RC_VBR_CFR;
    assert(iris_set_content_adaptive_coding(&inst, capture) == 0 && inst.writes == 3);
    assert(inst.payload == 0);

    inst.queue_error = -EIO;
    assert(iris_set_content_adaptive_coding(&inst, capture) == -EIO && inst.writes == 4);
    inst.codec = 0;
    cac->value = 1;
    assert(iris_set_content_adaptive_coding(&inst, capture) == -EINVAL && inst.writes == 4);
    return 0;
}
C

"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all "$work/check.c" -o "$work/check"
ulimit -c 0
"$work/check"
printf 'Iris adaptive coding port, rate control, layer and error checks passed.\n'
