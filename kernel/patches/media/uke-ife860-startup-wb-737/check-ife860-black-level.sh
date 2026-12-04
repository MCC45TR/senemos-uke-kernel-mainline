#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]]
root=$(realpath -e -- "$1")
kernel=$(realpath -e -- "$2")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
camss=$root/drivers/media/platform/qcom/camss
install -D -m 0644 "$kernel/include/uapi/linux/media/v4l2-isp.h" "$work/linux/media/v4l2-isp.h"
install -D -m 0644 "$root/include/uapi/linux/qcom-camss-config.h" "$work/linux/qcom-camss-config.h"
extract() {
    awk -v symbol="$2" '$0 ~ "^(static )?(bool|int|void) " symbol "\\(" { found=1 }
        found { print } found && /^}$/ {exit} END {if (!found) exit 1}' "$1"
}
cat > "$work/fixture.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <linux/qcom-camss-config.h>

#define BIT(n) (UINT32_C(1) << (n))
#define GENMASK(hi, lo) ((UINT32_MAX >> (31 - (hi))) & (UINT32_MAX << (lo)))
#define FIELD_MAX(mask) ((mask) >> __builtin_ctz(mask))
#define FIELD_PREP(mask, value) (((uint32_t)(value) << __builtin_ctz(mask)) & (mask))
#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
#define container_of(ptr, type, member) ((const type *)((const char *)(ptr) - offsetof(type, member)))
#define READ_ONCE(value) (value)
#define V4L2_PIX_FMT_NV12 0x3231564e
#define MSM_VFE_PAD_NUM_PIX 6
#define MSM_VFE_PAD_SRC_AWB 6
#define PIX_SETUP 0x87654321
#define AWB_SETUP 0x87654322

typedef uint32_t u32;
struct device { bool *of_node; };
struct camss { struct device *dev; };
struct vfe_device { u32 base; struct camss *camss; };
struct v4l2_pix_format_mplane { u32 width, height, pixelformat; };
struct vfe_awb_grid { u32 tile_width; };
struct vfe_output {
    struct { struct { struct { struct v4l2_pix_format_mplane pix_mp; } fmt; } active_fmt; } video_out;
    struct vfe_awb_grid awb_grid;
    bool awb_streaming;
};
struct vfe_line {
    struct vfe_device vfe;
    struct vfe_output output[MSM_VFE_PAD_NUM_PIX];
    unsigned num_pads;
    bool is_pix;
};
struct vb2_buffer { size_t payload; };
struct v4l2_isp_params_block_type_info {
    size_t size;
    int (*block_validate)(struct device *, const struct v4l2_isp_block_header *);
};

static bool machine_uke = true, camss_7675 = true;
static struct device device = { .of_node = &camss_7675 };
static struct camss camss = { .dev = &device };
static struct { u32 address, value; } writes[24];
static unsigned count;
static bool invalid_awb_geometry;

static bool of_device_is_compatible(const bool *node, const char *compatible)
{
    return *node && strcmp(compatible, "qcom,sm7675-camss") == 0;
}

static bool of_machine_is_compatible(const char *compatible)
{
    return machine_uke && strcmp(compatible, "xiaomi,uke") == 0;
}

static struct vfe_device *to_vfe(struct vfe_line *line) { return &line->vfe; }

static void writel_relaxed(u32 value, u32 address)
{
    assert(count < sizeof(writes) / sizeof(writes[0]));
    writes[count].address = address;
    writes[count++].value = value;
}

static void vfe_880_setup_pixel_pipe(struct vfe_device *vfe, struct vfe_line *line, u32 width, u32 height)
{
    assert(vfe == &line->vfe && width && height);
    writel_relaxed(1, PIX_SETUP);
}

static int vfe_780_awb_build_grid(struct vfe_line *line, struct vfe_awb_grid *grid)
{
    assert(line->is_pix);
    if (invalid_awb_geometry)
        return -EINVAL;
    grid->tile_width = 128;
    return 0;
}

static void vfe_880_awb_prepare(struct vfe_device *vfe, const struct vfe_awb_grid *grid)
{
    assert(vfe->camss == &camss && grid->tile_width == 128);
    writel_relaxed(1, AWB_SETUP);
}

#define vfe_880_set_wb_gain(vfe, cfg) assert((vfe) && (cfg))
#define vfe_880_set_color_correction(vfe, cfg) assert((vfe) && (cfg))
#define vfe_params_aec_bhist(vfe, line, cfg) assert((vfe) && (line) && (cfg))
#define vfe_880_set_demosaic_edges(vfe, cfg) assert((vfe) && (cfg))
#define vb2_get_plane_payload(vb, plane) ((void)(plane), (vb)->payload)
#define dev_dbg(dev, ...) (void)(dev)
C
{
    awk '/^#define IFE_BLS_/ { print }' "$camss/camss-vfe-880-pp.c"
    extract "$camss/camss-vfe-880-pp.c" vfe_880_set_black_level
    for symbol in vfe_780_is_fitted_uke vfe_line_prepare vfe_params_ife_black_level_validate vfe_params_apply; do
        extract "$camss/camss-vfe-780.c" "$symbol"
    done
    extract "$kernel/drivers/media/v4l2-core/v4l2-isp.c" v4l2_isp_params_validate_buffer
} >> "$work/fixture.c"
cat >> "$work/fixture.c" <<'C'

static struct vfe_line make_pixel_line(void)
{
    struct vfe_line line = {
        .vfe = { .camss = &camss }, .is_pix = true, .num_pads = 7,
    };
    line.output[0].video_out.active_fmt.fmt.pix_mp =
        (struct v4l2_pix_format_mplane){ 1360, 768, V4L2_PIX_FMT_NV12 };
    return line;
}

static struct camss_params_ife_black_level config(u32 offset)
{
    return (struct camss_params_ife_black_level) {
        .header = { .type = CAMSS_PARAMS_IFE_BLACK_LEVEL, .size = sizeof(struct camss_params_ife_black_level),
                    .flags = V4L2_ISP_PARAMS_FL_BLOCK_ENABLE },
        .black_level = offset,
    };
}

static void verify_program(u32 offset, u32 expected_scale)
{
    const struct camss_params_ife_black_level cfg = config(offset);
    struct vfe_line line = make_pixel_line();
    struct vfe_device *vfe = &line.vfe;
    static const u32 registers[] = {0x4b68, 0x4b6c, 0x4b70, 0x4b74, 0x4b78, 0x4b7c, 0x4b60};
    count = 0;
    assert(vfe_params_ife_black_level_validate(vfe->camss->dev, &cfg.header) == 0);
    vfe_880_set_black_level(vfe, &cfg);
    assert(count == sizeof(registers) / sizeof(registers[0]));
    for (unsigned i = 0; i < count; i++)
        assert(writes[i].address == registers[i]);
    assert(writes[0].value == offset << 14);
    assert(writes[1].value == expected_scale);
    for (unsigned i = 2; i < 6; i++)
        assert(writes[i].value == 0);
    assert(writes[6].value == 1);
}

int main(void)
{
    static const struct v4l2_isp_params_block_type_info types[] = {
        [CAMSS_PARAMS_IFE_BLACK_LEVEL] = { sizeof(struct camss_params_ife_black_level), vfe_params_ife_black_level_validate },
    };
    struct vfe_line line = make_pixel_line();
    struct { struct v4l2_isp_buffer buffer; struct camss_params_ife_black_level cfg; } packet;
    struct vb2_buffer vb;
    struct camss_params_ife_black_level cfg;
    const unsigned ntypes = sizeof(types) / sizeof(types[0]);

    verify_program(0, 2048);
    verify_program(16384, 2184);
    verify_program(65536, 2730);
    verify_program(262143, 131071);
    puts("PASS: independent pedestal, truncating Q11 scale and saturated endpoint register vectors");

    cfg = config(262144);
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    cfg.black_level = 64;
    cfg._pad = 1;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    cfg._pad = 0;
    cfg.header.flags = 0x8000;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    cfg.header.flags = V4L2_ISP_PARAMS_FL_BLOCK_DISABLE | V4L2_ISP_PARAMS_FL_BLOCK_ENABLE;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    cfg.header.flags = V4L2_ISP_PARAMS_FL_BLOCK_DISABLE;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    cfg.header.size = sizeof(cfg.header);
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == 0);
    cfg.header.flags = V4L2_ISP_PARAMS_FL_BLOCK_ENABLE;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EINVAL);
    machine_uke = false;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EOPNOTSUPP);
    machine_uke = true;
    camss_7675 = false;
    assert(vfe_params_ife_black_level_validate(&device, &cfg.header) == -EOPNOTSUPP);
    camss_7675 = true;
    puts("PASS: malformed and unsupported device requests were rejected");

    packet = (typeof(packet)){ .cfg = config(16384) };
    packet.buffer.version = V4L2_ISP_PARAMS_VERSION_V1;
    packet.buffer.data_size = sizeof(packet.cfg);
    vb.payload = offsetof(struct v4l2_isp_buffer, data) + packet.buffer.data_size;
    assert(v4l2_isp_params_validate_buffer(&device, &vb, &packet.buffer, types, ntypes) == 0);
    count = 0;
    vfe_params_apply(&line.vfe, &line, &packet.buffer);
    assert(count == 7 && writes[6].value == 1);
    line.is_pix = false;
    count = 0;
    vfe_params_apply(&line.vfe, &line, &packet.buffer);
    assert(count == 0);
    line.is_pix = true;
    line.output[0].video_out.active_fmt.fmt.pix_mp.pixelformat = 0;
    vfe_params_apply(&line.vfe, &line, &packet.buffer);
    assert(count == 0);
    line = make_pixel_line();
    packet.cfg.header.flags = V4L2_ISP_PARAMS_FL_BLOCK_DISABLE;
    packet.cfg.header.size = sizeof(packet.cfg.header);
    packet.buffer.data_size = sizeof(packet.cfg.header);
    vb.payload = offsetof(struct v4l2_isp_buffer, data) + packet.buffer.data_size;
    assert(v4l2_isp_params_validate_buffer(&device, &vb, &packet.buffer, types, ntypes) == 0);
    vfe_params_apply(&line.vfe, &line, &packet.buffer);
    assert(count == 1 && writes[0].address == 0x4b60 && writes[0].value == 0);
    puts("PASS: actual generic QCIP validation and native dispatch, bypass, RDI and non-NV12 controls");

    line.output[5].awb_streaming = true;
    invalid_awb_geometry = true;
    count = 0;
    assert(vfe_line_prepare(&line) == -EINVAL && count == 0);
    invalid_awb_geometry = false;
    assert(vfe_line_prepare(&line) == 0 && count == 3 && writes[0].address == 0x4b60 &&
           writes[0].value == 0 && writes[1].address == PIX_SETUP && writes[2].address == AWB_SETUP);
    machine_uke = false;
    count = 0;
    assert(vfe_line_prepare(&line) == 0 && count == 2 && writes[0].address == PIX_SETUP && writes[1].address == AWB_SETUP);
    machine_uke = true;
    line.output[5].awb_streaming = false;
    line.output[0].video_out.active_fmt.fmt.pix_mp.pixelformat = 0;
    count = 0;
    assert(vfe_line_prepare(&line) == 0 && count == 1 && writes[0].address == 0x4b60 && writes[0].value == 0);
    line.is_pix = false;
    line.num_pads = 2;
    count = 0;
    assert(vfe_line_prepare(&line) == 0 && count == 0);
    puts("PASS: fitted PIX restart clears an earlier setting even after format change, RDI remains unchanged");
    puts("PASS: invalid AWB geometry causes zero startup writes");
    return 0;
}
C
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$work" "$work/fixture.c" -o "$work/fixture"
"$work/fixture"
