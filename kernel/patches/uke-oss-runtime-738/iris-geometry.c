// SPDX-License-Identifier: GPL-2.0-only
/* Execute the driver format, selection and HFI packing paths without firmware. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <linux/videodev2.h>

typedef uint32_t u32;
typedef uint64_t u64;
#include "iris-rect.h"
enum { ENCODER, DECODER, PROFILE_HEVC = 0, BUF_INPUT = 0, BUF_OUTPUT = 1 };
struct platform_inst_caps {
	u32 min_frame_width, max_frame_width, min_frame_height, max_frame_height;
	u32 max_mbpf, max_mbps, max_frame_rate, max_operating_rate;
	u32 mb_cycles_vsp, mb_cycles_vpp, mb_cycles_fw, mb_cycles_fw_vpp;
};
struct iris_inst;
struct iris_platform_data {
	const struct platform_inst_caps *(*get_inst_caps)(struct iris_inst *, u32);
	const struct platform_inst_caps *inst_caps;
	u32 max_core_mbps;
};
struct iris_core { const struct iris_platform_data *iris_platform_data; };
struct vb2_queue { bool busy; };
struct iris_inst {
	struct iris_core *core;
	struct v4l2_format *fmt_src, *fmt_dst;
	struct iris_hfi_rect_desc crop, compose;
	u32 enc_raw_width, enc_raw_height, enc_scale_width, enc_scale_height;
	u32 codec, domain, frame_rate, frame_rate_q16, operating_rate, operating_rate_q16;
	struct { u32 size, min_count; } buffers[2];
	struct { u32 value; } fw_caps[1];
	struct vb2_queue *m2m_ctx;
	bool rotate, lock;
};
struct file { struct iris_inst *inst; };
struct iris_inst_hfi_gen2 { struct { u32 crop_offsets[2]; } src_subcr_params; };
static struct iris_inst_hfi_gen2 hfi;
static const struct iris_platform_data sm7675_data, other;
static u32 payload_copy[2];
static int iris_hfi_gen2_session_set_property(struct iris_inst *inst, int prop,
					     int flags, u32 port, int kind,
					     void *data, size_t len)
{
	assert(inst && !prop && !flags && !kind && len == sizeof(payload_copy));
	assert(port == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE ||
	       port == V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
	memcpy(payload_copy, data, len);
	return 0;
}
static void unlock(bool **lock)
{
	assert(**lock);
	**lock = false;
}
static bool *lock_instance(bool *lock)
{
	assert(!*lock);
	*lock = true;
	return lock;
}
#define guard(type) bool *held __attribute__((cleanup(unlock))) = lock_instance
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define DIV_ROUND_UP(n, a) (((n) + (a) - 1) / (a))
#define roundup(n, a) (DIV_ROUND_UP(n, a) * (a))
#define ALIGN(n, a) (((n) + (a) - 1) & ~((a) - 1))
#define BIT(n) (1U << (n))
#define max(x, y) ((x) > (y) ? (x) : (y))
#define min(x, y) ((x) < (y) ? (x) : (y))
#define min_t(t, x, y) min((t)(x), (t)(y))
#define div_u64(n, d) ((n) / (d))
#define FIELD_PREP(mask, v) (((v) & 0xffffU) << 16)
#define iris_get_inst(file) ((file)->inst)
#define v4l2_m2m_get_src_vq(ctx) (&(ctx)[0])
#define v4l2_m2m_get_dst_vq(ctx) (&(ctx)[1])
#define v4l2_m2m_get_vq(ctx, t) (&(ctx)[!V4L2_TYPE_IS_OUTPUT(t)])
#define vb2_is_busy(q) ((q)->busy)
#define iris_yuv_buffer_size_qc10c(f) 1
#define iris_yuv_buffer_size_p010(f) 1
#define iris_get_buffer_size(i, t) ((i)->fmt_dst->fmt.pix_mp.height + (t))
#define iris_vpu_buf_count(i, t) 1
#define to_iris_inst_hfi_gen2(i) (&hfi)
#define is_rotation_90_or_270(i) ((i)->rotate)
#define iris_hfi_gen2_get_port(i, plane) (plane)
#define HFI_PROP_CROP_OFFSETS 0
#define HFI_HOST_FLAGS_NONE 0
#define HFI_PAYLOAD_64_PACKED 0
#include "iris-geometry-under-test.h"
static const struct iris_platform_data sm7675_data = { .get_inst_caps = sm7675_get_inst_caps };
static const struct iris_platform_data other = { .inst_caps = &platform_inst_cap_sm7675 };

static void offsets(struct iris_inst *i, u32 type, u32 right, u32 bottom)
{
	u32 expected = (right << 16) | bottom;

	assert(!iris_hfi_gen2_set_crop_offsets(i, type));
	if (payload_copy[1] != expected)
		fprintf(stderr, "raw %ux%u crop %ux%u HFI %08x expected %08x\n",
			i->enc_raw_width, i->enc_raw_height, i->crop.width, i->crop.height,
			payload_copy[1], expected);
	assert(!payload_copy[0] && payload_copy[1] == expected);
	assert(!memcmp(payload_copy, hfi.src_subcr_params.crop_offsets, sizeof(payload_copy)));
}

static void select_size(struct file *file, u32 w, u32 h, int expected)
{
	struct iris_inst old = *file->inst;
	struct v4l2_format dst = *old.fmt_dst;
	struct v4l2_selection s = { .type = V4L2_BUF_TYPE_VIDEO_OUTPUT,
		.target = V4L2_SEL_TGT_CROP, .r = { 5, 7, w, h } };

	assert(iris_s_selection(file, NULL, &s) == expected && !file->inst->lock);
	if (expected) {
		assert(!memcmp(&old, file->inst, sizeof(old)));
		assert(!memcmp(&dst, old.fmt_dst, sizeof(dst)));
	} else {
		assert(!s.r.left && !s.r.top);
		assert(file->inst->crop.width == w && file->inst->crop.height == h);
		assert(file->inst->enc_scale_width == w && file->inst->enc_scale_height == h);
	}
}

static void exercise(u32 codec, u32 index, u32 w, u32 h)
{
	static const u32 formats[] = { V4L2_PIX_FMT_NV12, V4L2_PIX_FMT_QC08C,
				       V4L2_PIX_FMT_P010, V4L2_PIX_FMT_QC10C };
	const u32 in = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	const u32 out = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	struct v4l2_format src = { .type = in }, dst = { .type = out }, req = src;
	struct v4l2_fmtdesc fmt = { .type = in, .index = index };
	struct v4l2_frmivalenum rate = { .pixel_format = formats[index], .width = w, .height = h };
	struct vb2_queue queues[2] = { 0 };
	struct iris_core core = { &sm7675_data };
	struct iris_inst i = { .core = &core, .fmt_src = &src, .fmt_dst = &dst,
		.domain = ENCODER, .codec = codec, .m2m_ctx = queues };
	struct file file = { &i };
	bool hevc = codec == V4L2_PIX_FMT_HEVC;
	u32 min_size = hevc ? 96 : 128, align = hevc ? 32 : 16;
	u32 targets[] = { V4L2_SEL_TGT_CROP, V4L2_SEL_TGT_CROP_BOUNDS, V4L2_SEL_TGT_CROP_DEFAULT };
	u32 pitch = roundup(w, index == 3 ? 192 : 128);
	u32 lines = roundup(h, index == 3 ? 16 : 32);
	u32 mb = pitch * lines / 256;
	u32 limit = hevc ? 2088960 : 2073600;

	if (!hevc && index >= 2) {
		assert(iris_venc_enum_fmt(&i, &fmt) == -EINVAL);
		assert(iris_enum_frameintervals(&file, NULL, &rate) == -EINVAL);
		return;
	}
	assert(!iris_venc_enum_fmt(&i, &fmt) && fmt.pixelformat == formats[index]);
	if (mb > 34560 || pitch > 4096 || lines > 4096 ||
	    (index >= 2 && ((w | h) & 1))) {
		assert(iris_enum_frameintervals(&file, NULL, &rate) == -EINVAL);
		req.fmt.pix_mp.pixelformat = fmt.pixelformat;
		req.fmt.pix_mp.width = w;
		req.fmt.pix_mp.height = h;
		assert(iris_venc_s_fmt(&i, &req) == -EINVAL);
		assert(!i.enc_raw_width && !i.enc_raw_height);
		return;
	}
	assert(!iris_enum_frameintervals(&file, NULL, &rate));
	assert(rate.stepwise.min.numerator == 65536);
	assert(rate.stepwise.min.denominator == min(480ULL << 16, ((u64)limit << 16) / mb));
	dst.fmt.pix_mp.pixelformat = codec;
	req.fmt.pix_mp.pixelformat = fmt.pixelformat;
	req.fmt.pix_mp.width = w;
	req.fmt.pix_mp.height = h;
	assert(!iris_venc_s_fmt(&i, &req));
	assert(src.fmt.pix_mp.width == roundup(w, index == 3 ? 192 : 128));
	assert(src.fmt.pix_mp.height == roundup(h, index == 3 ? 16 : 32));
	assert(i.enc_raw_width == w && i.enc_raw_height == h);
	assert(!iris_check_resolution_supported(&i) && !iris_check_inst_mbpf(&i));
	i.frame_rate_q16 = rate.stepwise.min.denominator;
	assert(!iris_check_inst_mbps(&i));
	i.frame_rate_q16++;
	assert(iris_check_inst_mbps(&i) == -ENOMEM);
	i.frame_rate_q16--;
	i.operating_rate_q16 = i.frame_rate_q16 + 1;
	assert(iris_check_inst_mbps(&i) == -ENOMEM);
	i.operating_rate_q16 = i.frame_rate_q16;
	assert(iris_venc_validate_bit_depth(&i) == (index >= 2 ? -EINVAL : 0));
	if (hevc) {
		i.fw_caps[PROFILE_HEVC].value = V4L2_MPEG_VIDEO_HEVC_PROFILE_MAIN_10;
		assert(iris_venc_validate_bit_depth(&i) == (index >= 2 ? 0 : -EINVAL));
	}
	offsets(&i, in, 0, 0);
	for (u32 n = 0; n < ARRAY_SIZE(targets); n++) {
		struct v4l2_selection s = { .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .target = targets[n] };

		assert(!iris_g_selection(&file, NULL, &s) && !i.lock);
		assert(!s.r.top && !s.r.left && s.r.width == w && s.r.height == h);
	}
	req.fmt.pix_mp.pixelformat = 0;
	assert(!iris_venc_s_fmt(&i, &req));
	assert(i.enc_raw_width == w && i.enc_raw_height == h);
	select_size(&file, w + 1, h, -EINVAL);
	select_size(&file, w, h + 1, -EINVAL);
	select_size(&file, w, 0, -EINVAL);
	if (index >= 2)
		select_size(&file, w - 1, h, -EINVAL);
	select_size(&file, min_size - 1, h, -EINVAL);
	select_size(&file, UINT32_MAX, UINT32_MAX, -EINVAL);
	for (int q = 0; q < 2; q++) {
		queues[q].busy = true;
		select_size(&file, w, h, 0);
		select_size(&file, min_size, min_size, -EBUSY);
		queues[q].busy = false;
	}
	select_size(&file, min_size, min_size, 0);
	offsets(&i, in, w - min_size, h - min_size);
	select_size(&file, w, h, 0);
	assert(dst.fmt.pix_mp.width == roundup(w, align));
	assert(dst.fmt.pix_mp.height == roundup(h, align));
	offsets(&i, in, 0, 0);
	offsets(&i, out, roundup(w, align) - w, roundup(h, align) - h);
	i.rotate = true;
	offsets(&i, out, roundup(h, align) - h, roundup(w, align) - w);
	printf("%s\t%.4s\t%s\t%ux%u\t%ux%u\t%u/65536\n", hevc ? "HEVC" : "H.264",
	       (char *)&fmt.pixelformat, index >= 2 ? "Main10" : "8 bit",
	       w, h, src.fmt.pix_mp.width, src.fmt.pix_mp.height, rate.stepwise.min.denominator);
}

int main(void)
{
	static const u32 frames[][2] = {
		{ 1920, 1080 }, { 1280, 720 }, { 640, 480 }, { 854, 480 },
		{ 1920, 1088 }, { 2560, 1440 }, { 3840, 2160 }, { 1080, 1920 },
		{ 3200, 2136 }, { 4096, 1920 }, { 855, 481 }, { 4096, 4096 }, { 4096, 2160 }, { 2160, 3840 },
	};
	struct iris_core core = { &other };
	struct v4l2_format src = { .fmt.pix_mp = { .width = 1920, .height = 1088 } };
	struct iris_inst i = { .core = &core, .fmt_src = &src, .domain = ENCODER,
		.enc_raw_width = 1920, .enc_raw_height = 1080 };
	struct file file = { &i };
	struct v4l2_selection s = { .type = V4L2_BUF_TYPE_VIDEO_OUTPUT,
		.target = V4L2_SEL_TGT_CROP_BOUNDS };

	for (u32 n = 0; n < ARRAY_SIZE(frames); n++)
		for (u32 j = 0; j < 4; j++) {
			exercise(V4L2_PIX_FMT_H264, j, frames[n][0], frames[n][1]);
			exercise(V4L2_PIX_FMT_HEVC, j, frames[n][0], frames[n][1]);
		}
	assert(!iris_g_selection(&file, NULL, &s) && s.r.height == 1088);
	i.domain = DECODER;
	core.iris_platform_data = &sm7675_data;
	assert(iris_s_selection(&file, NULL, &s) == -EINVAL);
	assert(iris_g_selection(&file, NULL, &s) == -EINVAL);
	i.crop.height = 720;
	s.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	assert(!iris_g_selection(&file, NULL, &s) && s.r.height == 720);
	puts("PASS Iris codec, profile, geometry, rate and HFI packing");
	return 0;
}
