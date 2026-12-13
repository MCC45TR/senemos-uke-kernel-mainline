#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]]
iris=$(realpath -e -- "$1")
work=$(mktemp -d)
trap 'rm -f -- "$work/contract" "$work/contract.c"; rmdir -- "$work"' EXIT
cat > "$work/contract.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
typedef uint16_t __le16;
enum { V4L2_PIX_FMT_H264, V4L2_PIX_FMT_HEVC };
enum iris_buffer_type { BUF_ROIMB_DELTAQP };
enum platform_inst_fw_cap_type { ROI_PARAMS };
enum { SZ_4K = 4096, SZ_16K = 16384 };
struct iris_buffers { u32 size; };
struct cap { const void *p_array; u32 elems; };
struct iris_roi_layout { u32 columns, rows, stride, size; };
struct iris_inst {
    u32 enc_raw_width, enc_raw_height, codec, allocations;
    struct cap fw_caps[1];
    struct iris_buffers buffers[1];
};
#define DIV_ROUND_UP(x, y) (((x) + (y) - 1) / (y))
#define ALIGN(x, y) (DIV_ROUND_UP(x, y) * (y))

static int iris_hfi_gen2_session_alloc_roi_metadata_buffer(struct iris_inst *inst)
{
    inst->allocations++;
    return -ENOMEM;
}
C
for entry in 'iris_buffer.c iris_get_roi_layout' 'iris_ctrls.c iris_set_roi_params'; do
    read -r file name <<< "$entry"
    awk -v prefix="int $name(" '
        index($0, prefix) == 1 { emit=1 }
        emit { print }
        emit && /^}$/ { complete++; emit=0 }
        END { exit complete != 1 }' "$iris/$file" >> "$work/contract.c"
done
cat >> "$work/contract.c" <<'C'

static void expect(u32 codec, u32 width, u32 height, u32 elems, u32 stride,
                   u32 rows, u32 payload_size, u32 allocation_size)
{
    static const int enabled = 1;
    struct iris_inst inst = {
        .enc_raw_width = width, .enc_raw_height = height, .codec = codec,
        .fw_caps = {{.p_array = &enabled, .elems = elems}}
    };
    struct iris_roi_layout layout;
    assert(iris_get_roi_layout(&inst, &layout) == 0);
    assert(layout.stride == stride && layout.rows == rows && layout.size == payload_size);
    assert(iris_set_roi_params(&inst, ROI_PARAMS) == -ENOMEM);
    assert(inst.buffers[BUF_ROIMB_DELTAQP].size == allocation_size);
    assert(inst.allocations == 1);
    inst.fw_caps[ROI_PARAMS].elems++;
    assert(iris_set_roi_params(&inst, ROI_PARAMS) == -EINVAL);
    assert(inst.allocations == 1);
    inst.fw_caps[ROI_PARAMS].p_array = 0;
    assert(iris_set_roi_params(&inst, ROI_PARAMS) == 0);
    assert(inst.allocations == 1);
}

int main(void)
{
    expect(V4L2_PIX_FMT_H264, 1280, 720, 3600, 80, 45, 7456, 24576);
    expect(V4L2_PIX_FMT_HEVC, 1280, 720, 920, 40, 23, 2096, 20480);
    expect(V4L2_PIX_FMT_H264, 8192, 4352, 139264, 512, 272, 278784, 294912);
    expect(V4L2_PIX_FMT_HEVC, 1919, 1079, 2040, 64, 34, 4608, 24576);
    puts("Cliffs ROI allocation and unchanged payload geometry verified.");
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined "$work/contract.c" -o "$work/contract"
"$work/contract"
awk '
    /^static void iris_hfi_gen2_get_buffer\(/ { serializer=1 }
    /^static int iris_hfi_gen2_session_queue_buffer\(/ { producer=1 }
    serializer && /buf->timestamp = buffer->timestamp;/ { exports_timestamp++ }
    producer && /iris_queue_metadata_buffers.*BUF_ROIMB_DELTAQP, buffer->index/ { pairs_index=NR }
    producer && /metadata->timestamp = buffer->timestamp;/ { pairs_timestamp=NR }
    producer && /iris_hfi_gen2_get_buffer.*metadata, &hfi_meta_buffer/ { serializes=NR }
    producer && /sizeof\(hfi_meta_buffer\)/ { appends=NR }
    producer && /iris_hfi_queue_cmd_write\(/ { submits=NR }
    /^}$/ { serializer=0; producer=0 }
    END {
        if (exports_timestamp!=1 || !pairs_index || pairs_index>=pairs_timestamp ||
            pairs_timestamp>=serializes || serializes>=appends || appends>=submits) exit 1;
        print "Companion HFI descriptor preserves the source index and timestamp."
    }' "$iris/iris_hfi_gen2_command.c"
