#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
iris=$1/drivers/media/platform/qcom/iris
{
    cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint32_t u32;

enum { BLUR_MODE, BLUR_RESOLUTION, ROTATION };
enum { V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE = 10, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE = 9 };
enum { HFI_PORT_BITSTREAM = 4, HFI_PAYLOAD_U32_ENUM = 6, HFI_PAYLOAD_32_PACKED = 3 };
enum { CAP_FLAG_CLIENT_SET = 32, HFI_HOST_FLAGS_NONE = 0 };

struct platform_inst_fw_cap { int value; unsigned int flags; };
struct v4l2_pix_format_mplane { u32 width, height; };
struct v4l2_format { struct { struct v4l2_pix_format_mplane pix_mp; } fmt; };
struct iris_inst;

struct iris_hfi_session_ops {
    int (*session_set_property)(struct iris_inst *, u32, u32, u32, u32, void *, u32);
};

struct iris_inst {
    struct platform_inst_fw_cap fw_caps[3];
    const struct iris_hfi_session_ops *hfi_session_ops;
    struct v4l2_format *fmt_src, *fmt_dst;
    struct { u32 width, height; } crop;
    u32 enc_raw_width, enc_raw_height, enc_scale_width, enc_scale_height;
};

static u32 calls, fail_on, ids[2], types[2], data[2];
static u32 buffer_width, buffer_height;

static u32 hfi_buffer_dpb_enc(u32 width, u32 height, bool ten_bit)
{
    assert(width && height && !ten_bit);
    buffer_width = width;
    buffer_height = height;
    return 4096;
}

static int packetize(struct iris_inst *inst, u32 id, u32 flags, u32 port,
                     u32 type, void *payload, u32 len)
{
    assert(inst && !flags && port == HFI_PORT_BITSTREAM && len == sizeof(u32) && calls < 2);
    ids[calls] = id;
    types[calls] = type;
    data[calls] = *(const u32 *)payload;
    return ++calls == fail_on ? -EIO : 0;
}
C
    sed -n '/^#define HFI_PROP_BLUR_/p' "$iris/iris_hfi_gen2_defines.h"
    sed -n '/^#define IRIS_BLUR_/p' "$iris/iris_platform_common.h"
    sed -n '/^static int iris_set_external_blur(/,/^}/p' "$iris/iris_ctrls.c"
    sed -n '/^bool is_rotation_90_or_270(/,/^}/p' "$iris/iris_utils.c"
    sed -n '/^static inline u32 iris_vpu_enc_get_bitstream_width(/,/^}/p;
             /^static inline u32 iris_vpu_enc_get_bitstream_height(/,/^}/p;
             /^inline bool is_scaling_enabled(/,/^}/p;
             /^u32 hfi_buffer_vpss_enc(/,/^}/p;
             /^static u32 iris_vpu_enc_vpss_size(/,/^}/p' "$iris/iris_vpu_buffer.c" |
        sed 's/^inline bool is_scaling_enabled/static inline bool is_scaling_enabled/'
    cat <<'C'
int main(void)
{
    const struct iris_hfi_session_ops ops = { .session_set_property = packetize };
    struct v4l2_format source = { .fmt.pix_mp = {1920, 1088} };
    struct v4l2_format target = source;
    struct iris_inst inst = {
        .hfi_session_ops = &ops, .crop = {1920, 1080},
        .fmt_src = &source, .fmt_dst = &target,
        .enc_raw_width = 1920, .enc_raw_height = 1080,
        .enc_scale_width = 1920, .enc_scale_height = 1080,
    };
    const u32 capture = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    const u32 valid = (960U << 16) | 540U;
    const u32 invalid[] = {0, 960U << 16, 540U, (1922U << 16) | 540U,
                           (960U << 16) | 1082U, (1920U << 16) | 1080U,
                           (959U << 16) | 540U};

    assert(iris_set_external_blur(&inst, capture) == 0 && calls == 0);
    assert(iris_vpu_enc_vpss_size(&inst) == 0);
    target.fmt.pix_mp.width = 1280;
    assert(iris_vpu_enc_vpss_size(&inst) == 4096 && buffer_width == 1280 && buffer_height == 1088);
    target = source;
    inst.fw_caps[BLUR_MODE].flags = CAP_FLAG_CLIENT_SET;
    inst.fw_caps[BLUR_MODE].value = IRIS_BLUR_EXTERNAL;
    for (unsigned int i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        inst.fw_caps[BLUR_RESOLUTION].value = invalid[i];
        assert(iris_set_external_blur(&inst, capture) == -EINVAL && calls == 0);
    }
    inst.fw_caps[BLUR_RESOLUTION].value = valid;
    inst.enc_scale_width = 960;
    assert(iris_set_external_blur(&inst, capture) == -EINVAL && calls == 0);
    inst.enc_scale_width = 1920;

    assert(iris_set_external_blur(&inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) == 0 && calls == 0);
    assert(iris_set_external_blur(&inst, capture) == 0 && calls == 2);
    assert(ids[0] == 0x0300014e && types[0] == HFI_PAYLOAD_U32_ENUM && data[0] == 1);
    assert(ids[1] == 0x0300014f && types[1] == HFI_PAYLOAD_32_PACKED && data[1] == valid);
    assert(iris_vpu_enc_vpss_size(&inst) == 4096 && buffer_width == 1920 && buffer_height == 1088);
    inst.fw_caps[ROTATION].value = 90;
    assert(iris_vpu_enc_vpss_size(&inst) == 4096 && buffer_width == 1088 && buffer_height == 1920);
    inst.fw_caps[ROTATION].value = 270;
    assert(iris_vpu_enc_vpss_size(&inst) == 4096 && buffer_width == 1088 && buffer_height == 1920);

    calls = 0;
    fail_on = 1;
    assert(iris_set_external_blur(&inst, capture) == -EIO && calls == 1);
    calls = 0;
    fail_on = 2;
    assert(iris_set_external_blur(&inst, capture) == -EIO && calls == 2);
    calls = 0;
    inst.fw_caps[BLUR_MODE].value = IRIS_BLUR_NONE;
    assert(iris_set_external_blur(&inst, capture) == 0 && calls == 1 && data[0] == 0);
    assert(iris_vpu_enc_vpss_size(&inst) == 0);
}
C
} > "$work/test.c"

"$CC" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all "$work/test.c" -o "$work/test"
"$work/test"
printf 'Cliffs external blur packing, port, geometry, VPSS allocation and firmware error handling passed.\n'
