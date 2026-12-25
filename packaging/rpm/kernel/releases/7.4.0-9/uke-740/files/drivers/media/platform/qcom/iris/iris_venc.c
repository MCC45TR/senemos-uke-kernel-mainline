// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2025 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <media/v4l2-event.h>
#include <media/v4l2-mem2mem.h>

#include "iris_buffer.h"
#include "iris_common.h"
#include "iris_ctrls.h"
#include "iris_instance.h"
#include "iris_power.h"
#include "iris_utils.h"
#include "iris_venc.h"
#include "iris_vpu_buffer.h"

int iris_venc_inst_init(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	struct v4l2_format *f;

	inst->fmt_src = kzalloc_obj(*inst->fmt_src);
	inst->fmt_dst = kzalloc_obj(*inst->fmt_dst);
	if (!inst->fmt_src || !inst->fmt_dst) {
		kfree(inst->fmt_src);
		kfree(inst->fmt_dst);
		return -ENOMEM;
	}

	f = inst->fmt_dst;
	f->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	f->fmt.pix_mp.width = DEFAULT_WIDTH;
	f->fmt.pix_mp.height = DEFAULT_HEIGHT;
	f->fmt.pix_mp.pixelformat = V4L2_PIX_FMT_H264;
	inst->codec = f->fmt.pix_mp.pixelformat;
	f->fmt.pix_mp.num_planes = 1;
	f->fmt.pix_mp.plane_fmt[0].bytesperline = 0;
	f->fmt.pix_mp.plane_fmt[0].sizeimage = iris_get_buffer_size(inst, BUF_OUTPUT);
	f->fmt.pix_mp.field = V4L2_FIELD_NONE;
	f->fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	f->fmt.pix_mp.xfer_func = V4L2_XFER_FUNC_DEFAULT;
	f->fmt.pix_mp.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	f->fmt.pix_mp.quantization = V4L2_QUANTIZATION_DEFAULT;
	inst->buffers[BUF_OUTPUT].min_count = iris_vpu_buf_count(inst, BUF_OUTPUT);
	inst->buffers[BUF_OUTPUT].size = f->fmt.pix_mp.plane_fmt[0].sizeimage;

	f = inst->fmt_src;
	f->type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	f->fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
	f->fmt.pix_mp.width = ALIGN(DEFAULT_WIDTH, 128);
	f->fmt.pix_mp.height = ALIGN(DEFAULT_HEIGHT, 32);
	f->fmt.pix_mp.num_planes = 1;
	f->fmt.pix_mp.plane_fmt[0].bytesperline = ALIGN(DEFAULT_WIDTH, 128);
	f->fmt.pix_mp.plane_fmt[0].sizeimage = iris_get_buffer_size(inst, BUF_INPUT);
	f->fmt.pix_mp.field = V4L2_FIELD_NONE;
	f->fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	f->fmt.pix_mp.xfer_func = V4L2_XFER_FUNC_DEFAULT;
	f->fmt.pix_mp.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	f->fmt.pix_mp.quantization = V4L2_QUANTIZATION_DEFAULT;
	inst->buffers[BUF_INPUT].min_count = iris_vpu_buf_count(inst, BUF_INPUT);
	inst->buffers[BUF_INPUT].size = f->fmt.pix_mp.plane_fmt[0].sizeimage;

	inst->crop.left = 0;
	inst->crop.top = 0;
	inst->crop.width = DEFAULT_WIDTH;
	inst->crop.height = DEFAULT_HEIGHT;

	inst->operating_rate = DEFAULT_FPS;
	inst->frame_rate = DEFAULT_FPS;

	inst->enc_raw_width = DEFAULT_WIDTH;
	inst->enc_raw_height = DEFAULT_HEIGHT;
	inst->enc_scale_width = DEFAULT_WIDTH;
	inst->enc_scale_height = DEFAULT_HEIGHT;

	memcpy(&inst->fw_caps[0], &core->inst_fw_caps_enc[0],
	       INST_FW_CAP_MAX * sizeof(struct platform_inst_fw_cap));

	return iris_ctrls_init(inst);
}

static const u32 iris_venc_formats_cap[] = {
	[IRIS_FMT_H264] = V4L2_PIX_FMT_H264,
	[IRIS_FMT_HEVC] = V4L2_PIX_FMT_HEVC,
};

static const u32 iris_venc_formats_out[] = {
	[IRIS_FMT_NV12] = V4L2_PIX_FMT_NV12,
	[IRIS_FMT_QC08C] = V4L2_PIX_FMT_QC08C,
	[IRIS_FMT_TP10] = V4L2_PIX_FMT_P010,
	[IRIS_FMT_QC10C] = V4L2_PIX_FMT_QC10C,
};

static bool iris_venc_main10_supported(struct iris_inst *inst)
{
	return inst->core->iris_platform_data == &sm7675_data &&
		inst->codec == V4L2_PIX_FMT_HEVC;
}

static bool check_format(struct iris_inst *inst, u32 pixfmt, u32 type)
{
	unsigned int size, i;
	const u32 *fmt;

	if (iris_fmt_is_10bit(pixfmt) && !iris_venc_main10_supported(inst))
		return false;

	switch (type) {
	case V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE:
		fmt = iris_venc_formats_out;
		size = ARRAY_SIZE(iris_venc_formats_out);
		break;
	case V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE:
		fmt = iris_venc_formats_cap;
		size = ARRAY_SIZE(iris_venc_formats_cap);
		break;
	default:
		return false;
	}

	for (i = 0; i < size; i++) {
		if (fmt[i] == pixfmt)
			return true;
	}

	return false;
}

static u32 find_format_by_index(struct iris_inst *inst, u32 index, u32 type)
{
	unsigned int size;
	const u32 *fmt;

	switch (type) {
	case V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE:
		fmt = iris_venc_formats_out;
		size = ARRAY_SIZE(iris_venc_formats_out);
		break;
	case V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE:
		fmt = iris_venc_formats_cap;
		size = ARRAY_SIZE(iris_venc_formats_cap);
		break;
	default:
		return 0;
	}

	if (index >= size)
		return 0;

	return check_format(inst, fmt[index], type) ? fmt[index] : 0;
}

int iris_venc_enum_fmt(struct iris_inst *inst, struct v4l2_fmtdesc *f)
{
	u32 fmt;

	switch (f->type) {
	case V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE:
		fmt = find_format_by_index(inst, f->index, f->type);
		if (!fmt)
			return -EINVAL;

		f->pixelformat = fmt;
		break;
	case V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE:
		fmt = find_format_by_index(inst, f->index, f->type);
		if (!fmt)
			return -EINVAL;

		f->pixelformat = fmt;
		f->flags = V4L2_FMT_FLAG_COMPRESSED | V4L2_FMT_FLAG_ENC_CAP_FRAME_INTERVAL;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

/* Use the stored dimensions for both ENUM_FRAMEINTERVALS and TRY_FMT. */
int iris_venc_raw_geometry(const struct platform_inst_caps *caps, u32 pixfmt,
			   u32 *width, u32 *height)
{
	u32 w = *width, h = *height;

	if (w < caps->min_frame_width || w > caps->max_frame_width ||
	    h < caps->min_frame_height || h > caps->max_frame_height ||
	    (iris_fmt_is_10bit(pixfmt) && ((w | h) & 1)))
		return -EINVAL;

	if (pixfmt == V4L2_PIX_FMT_QC10C) {
		w = roundup(w, 192);
		h = ALIGN(h, 16);
	} else {
		w = ALIGN(w, IRIS_ENC_RAW_WIDTH_ALIGN);
		h = ALIGN(h, IRIS_ENC_RAW_HEIGHT_ALIGN);
	}
	if (w > caps->max_frame_width || h > caps->max_frame_height ||
	    NUM_MBS_PER_FRAME(h, w) > caps->max_mbpf)
		return -EINVAL;

	*width = w;
	*height = h;
	return 0;
}

int iris_venc_try_fmt(struct iris_inst *inst, struct v4l2_format *f)
{
	struct v4l2_pix_format_mplane *pixmp = &f->fmt.pix_mp;
	struct v4l2_format *f_inst;
	bool supported;

	memset(pixmp->reserved, 0, sizeof(pixmp->reserved));
	supported = check_format(inst, pixmp->pixelformat, f->type);
	switch (f->type) {
	case V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE:
		if (!supported) {
			f_inst = inst->fmt_src;
			if (inst->core->iris_platform_data == &sm7675_data) {
				pixmp->width = inst->enc_raw_width;
				pixmp->height = inst->enc_raw_height;
			} else {
				pixmp->width = f_inst->fmt.pix_mp.width;
				pixmp->height = f_inst->fmt.pix_mp.height;
			}
			f->fmt.pix_mp.pixelformat = f_inst->fmt.pix_mp.pixelformat;
		}
		break;
	case V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE:
		if (!supported) {
			f_inst = inst->fmt_dst;
			f->fmt.pix_mp.width = f_inst->fmt.pix_mp.width;
			f->fmt.pix_mp.height = f_inst->fmt.pix_mp.height;
			f->fmt.pix_mp.pixelformat = f_inst->fmt.pix_mp.pixelformat;
		}
		break;
	default:
		return -EINVAL;
	}

	if (pixmp->field == V4L2_FIELD_ANY)
		pixmp->field = V4L2_FIELD_NONE;

	if (f->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE &&
	    inst->core->iris_platform_data == &sm7675_data &&
	    !iris_fmt_is_10bit(pixmp->pixelformat)) {
		const struct platform_inst_caps *caps = iris_get_inst_caps(inst, inst->codec);
		u32 width = pixmp->width, height = pixmp->height;

		if (iris_venc_raw_geometry(caps, pixmp->pixelformat, &width, &height))
			return -EINVAL;
	} else if (iris_fmt_is_10bit(pixmp->pixelformat)) {
		const struct platform_inst_caps *caps = iris_get_inst_caps(inst, inst->codec);
		bool compressed = pixmp->pixelformat == V4L2_PIX_FMT_QC10C;
		u32 width = pixmp->width, height = pixmp->height;

		if (f->type != V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE ||
		    !iris_venc_main10_supported(inst) ||
		    iris_venc_raw_geometry(caps, pixmp->pixelformat, &width, &height))
			return -EINVAL;
		pixmp->width = width;
		pixmp->height = height;
		pixmp->field = V4L2_FIELD_NONE;
		memset(pixmp->plane_fmt, 0, sizeof(pixmp->plane_fmt));
		if (compressed) {
			pixmp->plane_fmt[0].bytesperline = width * 4 / 3;
			pixmp->plane_fmt[0].sizeimage = iris_yuv_buffer_size_qc10c(f);
		} else {
			pixmp->plane_fmt[0].bytesperline = width * 2;
			pixmp->plane_fmt[0].sizeimage = iris_yuv_buffer_size_p010(f);
		}
	}

	pixmp->num_planes = 1;

	return 0;
}

static int iris_venc_s_fmt_output(struct iris_inst *inst, struct v4l2_format *f)
{
	const struct v4l2_pix_format_mplane *color = &f->fmt.pix_mp;
	struct v4l2_format *fmt;
	u32 codec_align;
	bool supported;
	int ret;

	ret = iris_venc_try_fmt(inst, f);
	if (ret)
		return ret;

	supported = check_format(inst, f->fmt.pix_mp.pixelformat, f->type);
	if (!supported)
		return -EINVAL;

	codec_align = (f->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_HEVC) ? 32 : 16;

	fmt = inst->fmt_dst;
	fmt->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	/*
	 * Restoring a full aligned crop also resets the scaling state.
	 * Keep the visible size when S_FMT propagates input padding.
	 */
	if ((inst->core->iris_platform_data == &sm7675_data &&
	     f->fmt.pix_mp.width == inst->enc_raw_width &&
	     f->fmt.pix_mp.height == inst->enc_raw_height) ||
	    f->fmt.pix_mp.width != inst->fmt_src->fmt.pix_mp.width ||
	    f->fmt.pix_mp.height != inst->fmt_src->fmt.pix_mp.height) {
		inst->enc_scale_width = f->fmt.pix_mp.width;
		inst->enc_scale_height = f->fmt.pix_mp.height;
		fmt->fmt.pix_mp.width = ALIGN(f->fmt.pix_mp.width, codec_align);
		fmt->fmt.pix_mp.height = ALIGN(f->fmt.pix_mp.height, codec_align);
	}
	fmt->fmt.pix_mp.num_planes = 1;
	fmt->fmt.pix_mp.plane_fmt[0].bytesperline = 0;
	fmt->fmt.pix_mp.plane_fmt[0].sizeimage = iris_get_buffer_size(inst, BUF_OUTPUT);

	if (f->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_HEVC &&
	    iris_fmt_is_10bit(inst->fmt_src->fmt.pix_mp.pixelformat))
		color = &inst->fmt_src->fmt.pix_mp;
	else if (f->fmt.pix_mp.colorspace != V4L2_COLORSPACE_DEFAULT &&
		 f->fmt.pix_mp.colorspace != V4L2_COLORSPACE_REC709)
		f->fmt.pix_mp.colorspace = V4L2_COLORSPACE_DEFAULT;
	fmt->fmt.pix_mp.colorspace = color->colorspace;
	fmt->fmt.pix_mp.xfer_func = color->xfer_func;
	fmt->fmt.pix_mp.ycbcr_enc = color->ycbcr_enc;
	fmt->fmt.pix_mp.quantization = color->quantization;

	inst->buffers[BUF_OUTPUT].min_count = iris_vpu_buf_count(inst, BUF_OUTPUT);
	inst->buffers[BUF_OUTPUT].size = fmt->fmt.pix_mp.plane_fmt[0].sizeimage;
	fmt->fmt.pix_mp.pixelformat = f->fmt.pix_mp.pixelformat;
	inst->codec = f->fmt.pix_mp.pixelformat;
	memcpy(f, fmt, sizeof(struct v4l2_format));

	return 0;
}

static int iris_venc_s_fmt_input(struct iris_inst *inst, struct v4l2_format *f)
{
	struct v4l2_format *fmt, *output_fmt;
	u32 raw_width = f->fmt.pix_mp.width;
	u32 raw_height = f->fmt.pix_mp.height;
	bool supported = check_format(inst, f->fmt.pix_mp.pixelformat, f->type);
	bool sm7675 = inst->core->iris_platform_data == &sm7675_data;
	bool ten_bit;
	int ret;

	ret = iris_venc_try_fmt(inst, f);
	if (ret)
		return ret;

	if (!check_format(inst, f->fmt.pix_mp.pixelformat, f->type))
		return -EINVAL;

	ten_bit = iris_fmt_is_10bit(f->fmt.pix_mp.pixelformat);
	if (!ten_bit) {
		raw_width = f->fmt.pix_mp.width;
		raw_height = f->fmt.pix_mp.height;
	} else if (!supported) {
		raw_width = inst->enc_raw_width;
		raw_height = inst->enc_raw_height;
	}

	fmt = inst->fmt_src;
	fmt->type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	fmt->fmt.pix_mp.width = ten_bit ? f->fmt.pix_mp.width :
		ALIGN(f->fmt.pix_mp.width, IRIS_ENC_RAW_WIDTH_ALIGN);
	fmt->fmt.pix_mp.height = ten_bit ? f->fmt.pix_mp.height :
		ALIGN(f->fmt.pix_mp.height, IRIS_ENC_RAW_HEIGHT_ALIGN);
	fmt->fmt.pix_mp.num_planes = 1;
	fmt->fmt.pix_mp.pixelformat = f->fmt.pix_mp.pixelformat;
	fmt->fmt.pix_mp.plane_fmt[0].bytesperline =
		ten_bit ? f->fmt.pix_mp.plane_fmt[0].bytesperline : fmt->fmt.pix_mp.width;
	fmt->fmt.pix_mp.plane_fmt[0].sizeimage = iris_get_buffer_size(inst, BUF_INPUT);

	fmt->fmt.pix_mp.colorspace = f->fmt.pix_mp.colorspace;
	fmt->fmt.pix_mp.xfer_func = f->fmt.pix_mp.xfer_func;
	fmt->fmt.pix_mp.ycbcr_enc = f->fmt.pix_mp.ycbcr_enc;
	fmt->fmt.pix_mp.quantization = f->fmt.pix_mp.quantization;

	output_fmt = inst->fmt_dst;
	output_fmt->fmt.pix_mp.width = fmt->fmt.pix_mp.width;
	output_fmt->fmt.pix_mp.height = fmt->fmt.pix_mp.height;
	output_fmt->fmt.pix_mp.colorspace = fmt->fmt.pix_mp.colorspace;
	output_fmt->fmt.pix_mp.xfer_func = fmt->fmt.pix_mp.xfer_func;
	output_fmt->fmt.pix_mp.ycbcr_enc = fmt->fmt.pix_mp.ycbcr_enc;
	output_fmt->fmt.pix_mp.quantization = fmt->fmt.pix_mp.quantization;

	inst->buffers[BUF_INPUT].min_count = iris_vpu_buf_count(inst, BUF_INPUT);
	inst->buffers[BUF_INPUT].size = fmt->fmt.pix_mp.plane_fmt[0].sizeimage;
	output_fmt->fmt.pix_mp.plane_fmt[0].sizeimage = iris_get_buffer_size(inst, BUF_OUTPUT);
	inst->buffers[BUF_OUTPUT].size = output_fmt->fmt.pix_mp.plane_fmt[0].sizeimage;

	inst->enc_raw_width = raw_width;
	inst->enc_raw_height = raw_height;
	inst->enc_scale_width = raw_width;
	inst->enc_scale_height = raw_height;

	if (raw_width != inst->crop.width ||
	    raw_height != inst->crop.height) {
		inst->crop.top = 0;
		inst->crop.left = 0;
		inst->crop.width = sm7675 ? raw_width : fmt->fmt.pix_mp.width;
		inst->crop.height = sm7675 ? raw_height : fmt->fmt.pix_mp.height;

		iris_venc_s_fmt_output(inst, output_fmt);
	}

	memcpy(f, fmt, sizeof(struct v4l2_format));

	return 0;
}

int iris_venc_s_fmt(struct iris_inst *inst, struct v4l2_format *f)
{
	struct vb2_queue *q;

	q = v4l2_m2m_get_vq(inst->m2m_ctx, f->type);

	if (vb2_is_busy(q))
		return -EBUSY;

	if ((iris_fmt_is_10bit(f->fmt.pix_mp.pixelformat) ||
	     iris_fmt_is_10bit(inst->fmt_src->fmt.pix_mp.pixelformat)) &&
	    (vb2_is_busy(v4l2_m2m_get_vq(inst->m2m_ctx, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE)) ||
	     vb2_is_busy(v4l2_m2m_get_vq(inst->m2m_ctx, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE))))
		return -EBUSY;

	switch (f->type) {
	case V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE:
		return iris_venc_s_fmt_input(inst, f);
	case V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE:
		return iris_venc_s_fmt_output(inst, f);
	default:
		return -EINVAL;
	}
}

int iris_venc_validate_format(struct iris_inst *inst, u32 pixelformat)
{
	bool supported;

	supported = check_format(inst, pixelformat, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (!supported)
		supported = check_format(inst, pixelformat, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);

	return supported ? 0 : -EINVAL;
}

int iris_venc_subscribe_event(struct iris_inst *inst,
			      const struct v4l2_event_subscription *sub)
{
	switch (sub->type) {
	case V4L2_EVENT_EOS:
		return v4l2_event_subscribe(&inst->fh, sub, 0, NULL);
	case V4L2_EVENT_CTRL:
		return v4l2_ctrl_subscribe_event(&inst->fh, sub);
	default:
		return -EINVAL;
	}
}

static int iris_venc_set_visible_crop(struct iris_inst *inst, struct v4l2_selection *s)
{
	const struct platform_inst_caps *caps;
	struct v4l2_format fmt = *inst->fmt_dst;
	int ret;

	caps = iris_get_inst_caps(inst, inst->codec);
	if (s->r.width < caps->min_frame_width ||
	    s->r.height < caps->min_frame_height ||
	    s->r.width > inst->enc_raw_width ||
	    s->r.height > inst->enc_raw_height ||
	    (iris_fmt_is_10bit(inst->fmt_src->fmt.pix_mp.pixelformat) &&
	     ((s->r.width | s->r.height) & 1)))
		return -EINVAL;

	if (s->r.width == inst->crop.width &&
	    s->r.height == inst->crop.height &&
	    s->r.width == inst->enc_scale_width &&
	    s->r.height == inst->enc_scale_height)
		return 0;

	if (vb2_is_busy(v4l2_m2m_get_src_vq(inst->m2m_ctx)) ||
	    vb2_is_busy(v4l2_m2m_get_dst_vq(inst->m2m_ctx)))
		return -EBUSY;

	fmt.fmt.pix_mp.width = s->r.width;
	fmt.fmt.pix_mp.height = s->r.height;
	ret = iris_venc_s_fmt_output(inst, &fmt);
	if (ret)
		return ret;

	inst->crop.left = s->r.left;
	inst->crop.top = s->r.top;
	inst->crop.width = s->r.width;
	inst->crop.height = s->r.height;
	return 0;
}

int iris_venc_s_selection(struct iris_inst *inst, struct v4l2_selection *s)
{
	if (s->type != V4L2_BUF_TYPE_VIDEO_OUTPUT)
		return -EINVAL;

	switch (s->target) {
	case V4L2_SEL_TGT_CROP:
		s->r.left = 0;
		s->r.top = 0;

		if (s->r.width > inst->fmt_src->fmt.pix_mp.width ||
		    s->r.height > inst->fmt_src->fmt.pix_mp.height)
			return -EINVAL;

		if (inst->core->iris_platform_data == &sm7675_data)
			return iris_venc_set_visible_crop(inst, s);

		inst->crop.left = s->r.left;
		inst->crop.top = s->r.top;
		inst->crop.width = s->r.width;
		inst->crop.height = s->r.height;
		inst->fmt_dst->fmt.pix_mp.width = inst->crop.width;
		inst->fmt_dst->fmt.pix_mp.height = inst->crop.height;
		return iris_venc_s_fmt_output(inst, inst->fmt_dst);
	default:
		return -EINVAL;
	}
}

int iris_venc_s_param(struct iris_inst *inst, struct v4l2_streamparm *s_parm)
{
	const struct platform_inst_caps *caps = iris_get_inst_caps(inst, inst->codec);
	struct vb2_queue *src_q = v4l2_m2m_get_src_vq(inst->m2m_ctx);
	struct vb2_queue *dst_q = v4l2_m2m_get_dst_vq(inst->m2m_ctx);
	struct v4l2_fract *timeperframe = NULL;
	u32 default_rate = DEFAULT_FPS;
	bool is_frame_rate = false;
	u32 fps, rate_q16, max_rate, old_rate, old_q16;

	int ret = 0;

	if (s_parm->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) {
		timeperframe = &s_parm->parm.output.timeperframe;
		max_rate = caps->max_operating_rate;
		s_parm->parm.output.capability = V4L2_CAP_TIMEPERFRAME;
	} else {
		timeperframe = &s_parm->parm.capture.timeperframe;
		is_frame_rate = true;
		max_rate = caps->max_frame_rate;
		if (inst->fw_caps[MULTI_SLICE_MODE].value ==
		    V4L2_MPEG_VIDEO_MULTI_SLICE_MODE_MAX_MB)
			max_rate = min_t(u32, max_rate, IRIS_SM7675_MAX_SLICE_FPS);
		s_parm->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	}
	old_rate = is_frame_rate ? inst->frame_rate : inst->operating_rate;
	old_q16 = is_frame_rate ? inst->frame_rate_q16 : inst->operating_rate_q16;

	if (!timeperframe->denominator || !timeperframe->numerator) {
		timeperframe->numerator = 1;
		timeperframe->denominator = default_rate;
	}

	if (timeperframe->denominator < timeperframe->numerator)
		return -EINVAL;

	if ((u64)timeperframe->denominator > (u64)max_rate * timeperframe->numerator) {
		ret = -ENOMEM;
		goto reset_rate;
	}
	rate_q16 = div_u64((u64)timeperframe->denominator << 16, timeperframe->numerator);
	/* Clock estimates round up; HFI and the API retain the fractional rate. */
	fps = DIV_ROUND_UP(rate_q16, 1U << 16);

	if (is_frame_rate) {
		inst->frame_rate = fps;
		inst->frame_rate_q16 = rate_q16;
	} else {
		inst->operating_rate = fps;
		inst->operating_rate_q16 = rate_q16;
	}
	ret = iris_check_inst_mbps(inst);
	if (ret)
		goto reset_rate;

	if ((s_parm->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE && vb2_is_streaming(src_q)) ||
	    (s_parm->type == V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE && vb2_is_streaming(dst_q))) {
		ret = iris_check_core_mbpf(inst);
		if (ret)
			goto reset_rate;
		ret = iris_check_core_mbps(inst);
		if (ret)
			goto reset_rate;
	}

	timeperframe->numerator = 1U << 16;
	timeperframe->denominator = rate_q16;
	return 0;

reset_rate:
	if (ret) {
		if (is_frame_rate) {
			inst->frame_rate = old_rate;
			inst->frame_rate_q16 = old_q16;
		} else {
			inst->operating_rate = old_rate;
			inst->operating_rate_q16 = old_q16;
		}
	}

	return ret;
}

int iris_venc_g_param(struct iris_inst *inst, struct v4l2_streamparm *s_parm)
{
	struct v4l2_fract *timeperframe = NULL;

	if (s_parm->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) {
		timeperframe = &s_parm->parm.output.timeperframe;
		timeperframe->numerator = inst->operating_rate_q16 ? 1U << 16 : 1;
		timeperframe->denominator = inst->operating_rate_q16 ?
			inst->operating_rate_q16 : inst->operating_rate;
		s_parm->parm.output.capability = V4L2_CAP_TIMEPERFRAME;
	} else {
		timeperframe = &s_parm->parm.capture.timeperframe;
		timeperframe->numerator = inst->frame_rate_q16 ? 1U << 16 : 1;
		timeperframe->denominator = inst->frame_rate_q16 ?
			inst->frame_rate_q16 : inst->frame_rate;
		s_parm->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	}

	return 0;
}

static int iris_venc_validate_bit_depth(struct iris_inst *inst)
{
	bool ten_bit = iris_fmt_is_10bit(inst->fmt_src->fmt.pix_mp.pixelformat);
	bool main10 = inst->codec == V4L2_PIX_FMT_HEVC &&
		inst->fw_caps[PROFILE_HEVC].value == V4L2_MPEG_VIDEO_HEVC_PROFILE_MAIN_10;

	if (ten_bit && !iris_venc_main10_supported(inst))
		return -EINVAL;
	if (inst->core->iris_platform_data != &sm7675_data)
		return 0;
	return ten_bit == main10 ? 0 : -EINVAL;
}

int iris_venc_streamon_input(struct iris_inst *inst)
{
	int ret;

	ret = iris_venc_validate_bit_depth(inst);
	if (ret)
		return ret;

	ret = iris_set_properties(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	ret = iris_alloc_and_queue_persist_bufs(inst, BUF_ARP);
	if (ret)
		return ret;

	iris_get_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);

	ret = iris_destroy_dequeued_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	ret = iris_create_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	ret = iris_queue_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	/* ROI is delivered with RAW input. CAPTURE can start later or
	 * restart independently while RAW is still streaming.
	 */
	ret = iris_set_metadata_delivery(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	ret = iris_process_streamon_input(inst);
	if (ret)
		inst->roi_metadata_active = false;

	return ret;
}

int iris_venc_streamon_output(struct iris_inst *inst)
{
	int ret;

	ret = iris_venc_validate_bit_depth(inst);
	if (ret)
		return ret;

	if (inst->core->iris_platform_data == &sm7675_data) {
		inst->hfi_layer_type = 0;
		inst->hfi_layer_count = 0;
	}

	ret = iris_set_properties(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
	if (ret)
		goto error;

	ret = iris_set_venc_slice_count(inst);
	if (ret)
		goto error;

	ret = iris_alloc_and_queue_persist_bufs(inst, BUF_ARP);
	if (ret)
		return ret;

	iris_get_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);

	ret = iris_destroy_dequeued_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
	if (ret)
		goto error;

	ret = iris_create_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
	if (ret)
		goto error;

	ret = iris_queue_internal_buffers(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
	if (ret)
		goto error;

	ret = iris_process_streamon_output(inst);
	if (ret)
		goto error;

	return ret;

error:
	iris_session_streamoff(inst, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);

	return ret;
}

int iris_venc_qbuf(struct iris_inst *inst, struct vb2_v4l2_buffer *vbuf)
{
	struct iris_buffer *buf = to_iris_buffer(vbuf);
	struct vb2_buffer *vb2 = &vbuf->vb2_buf;
	struct vb2_queue *q;
	int ret;

	ret = iris_vb2_buffer_to_driver(vb2, buf);
	if (ret)
		return ret;

	q = v4l2_m2m_get_vq(inst->m2m_ctx, vb2->type);
	if (!vb2_is_streaming(q)) {
		buf->attr |= BUF_ATTR_DEFERRED;
		return 0;
	}

	iris_scale_power(inst);

	return iris_queue_buffer(inst, buf);
}

int iris_venc_start_cmd(struct iris_inst *inst)
{
	const struct iris_hfi_session_ops *hfi_ops = inst->hfi_session_ops;
	enum iris_inst_sub_state clear_sub_state = 0;
	struct vb2_queue *dst_vq;
	int ret;

	dst_vq = v4l2_m2m_get_dst_vq(inst->m2m_ctx);

	if (inst->sub_state & IRIS_INST_SUB_DRAIN &&
	    inst->sub_state & IRIS_INST_SUB_DRAIN_LAST) {
		vb2_clear_last_buffer_dequeued(dst_vq);
		clear_sub_state = IRIS_INST_SUB_DRAIN | IRIS_INST_SUB_DRAIN_LAST;
		if (inst->sub_state & IRIS_INST_SUB_INPUT_PAUSE) {
			if (hfi_ops->session_resume_drain) {
				ret = hfi_ops->session_resume_drain(inst,
					V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
				if (ret)
					return ret;
			}
			clear_sub_state |= IRIS_INST_SUB_INPUT_PAUSE;
		}
		if (inst->sub_state & IRIS_INST_SUB_OUTPUT_PAUSE) {
			if (hfi_ops->session_resume_drain) {
				ret = hfi_ops->session_resume_drain(inst,
					V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
				if (ret)
					return ret;
			}
			clear_sub_state |= IRIS_INST_SUB_OUTPUT_PAUSE;
		}
	} else {
		dev_err(inst->core->dev, "start called before receiving last_flag\n");
		iris_inst_change_state(inst, IRIS_INST_ERROR);
		return -EBUSY;
	}

	inst->last_buffer_dequeued = false;

	return iris_inst_change_sub_state(inst, clear_sub_state, 0);
}

int iris_venc_stop_cmd(struct iris_inst *inst)
{
	const struct iris_hfi_session_ops *hfi_ops = inst->hfi_session_ops;
	int ret;

	ret = hfi_ops->session_drain(inst, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE);
	if (ret)
		return ret;

	ret = iris_inst_change_sub_state(inst, 0, IRIS_INST_SUB_DRAIN);

	iris_scale_power(inst);

	return ret;
}
