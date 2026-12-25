// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/pm_runtime.h>
#include <media/v4l2-mem2mem.h>

#include "iris_instance.h"
#include "iris_utils.h"

const struct platform_inst_caps *iris_get_inst_caps(struct iris_inst *inst, u32 codec)
{
	const struct iris_platform_data *data = inst->core->iris_platform_data;

	return data->get_inst_caps ? data->get_inst_caps(inst, codec) : data->inst_caps;
}

bool iris_res_is_less_than(u32 width, u32 height,
			   u32 ref_width, u32 ref_height)
{
	u32 num_mbs = NUM_MBS_PER_FRAME(height, width);
	u32 max_side = max(ref_width, ref_height);

	if (num_mbs < NUM_MBS_PER_FRAME(ref_height, ref_width) &&
	    width < max_side &&
	    height < max_side)
		return true;

	return false;
}

int iris_get_mbpf(struct iris_inst *inst)
{
	struct v4l2_format *inp_f = inst->fmt_src;
	u32 height = max(inp_f->fmt.pix_mp.height, inst->crop.height);
	u32 width = max(inp_f->fmt.pix_mp.width, inst->crop.width);

	return NUM_MBS_PER_FRAME(height, width);
}

int iris_check_inst_mbps(struct iris_inst *inst)
{
	const struct platform_inst_caps *caps = iris_get_inst_caps(inst, inst->codec);
	u32 frame_rate = inst->frame_rate_q16 ? inst->frame_rate_q16 : inst->frame_rate << 16;
	u32 operating_rate = inst->operating_rate_q16 ? inst->operating_rate_q16 :
								inst->operating_rate << 16;
	u64 rate = max(frame_rate, operating_rate);

	/* Decoder rate is measured during queueing, not a declared stream interval. */
	if (inst->domain != ENCODER || !caps->max_mbps)
		return 0;
	if (rate > ((u64)min(caps->max_frame_rate, caps->max_operating_rate) << 16) ||
	    (u64)iris_get_mbpf(inst) * rate > ((u64)caps->max_mbps << 16))
		return -ENOMEM;
	return 0;
}

bool iris_split_mode_enabled(struct iris_inst *inst)
{
	return inst->fmt_dst->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_NV12 ||
		inst->fmt_dst->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_QC08C ||
		inst->fmt_dst->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_P010 ||
		inst->fmt_dst->fmt.pix_mp.pixelformat == V4L2_PIX_FMT_QC10C;
}

bool iris_fmt_is_8bit(u32 pixelformat)
{
	return pixelformat == V4L2_PIX_FMT_NV12 ||
		pixelformat == V4L2_PIX_FMT_QC08C;
}

bool iris_fmt_is_10bit(u32 pixelformat)
{
	return pixelformat == V4L2_PIX_FMT_P010 ||
		pixelformat == V4L2_PIX_FMT_QC10C;
}

void iris_helper_buffers_done(struct iris_inst *inst, unsigned int type,
			      enum vb2_buffer_state state)
{
	struct v4l2_m2m_ctx *m2m_ctx = inst->m2m_ctx;
	struct vb2_v4l2_buffer *buf;

	if (V4L2_TYPE_IS_OUTPUT(type)) {
		while ((buf = v4l2_m2m_src_buf_remove(m2m_ctx)))
			v4l2_m2m_buf_done(buf, state);
	} else if (V4L2_TYPE_IS_CAPTURE(type)) {
		while ((buf = v4l2_m2m_dst_buf_remove(m2m_ctx)))
			v4l2_m2m_buf_done(buf, state);
	}
}

int iris_wait_for_session_response(struct iris_inst *inst, bool is_flush)
{
	struct completion *done;
	int ret;

	done = is_flush ? &inst->flush_completion : &inst->completion;

	mutex_unlock(&inst->lock);
	ret = wait_for_completion_timeout(done, msecs_to_jiffies(HW_RESPONSE_TIMEOUT_VALUE));
	mutex_lock(&inst->lock);
	if (!ret) {
		iris_inst_change_state(inst, IRIS_INST_ERROR);
		return -ETIMEDOUT;
	}

	return 0;
}

struct iris_inst *iris_get_instance(struct iris_core *core, u32 session_id)
{
	struct iris_inst *inst;

	mutex_lock(&core->lock);
	list_for_each_entry(inst, &core->instances, list) {
		if (inst->session_id == session_id) {
			/*
			 * Take a reference under core->lock, paired with
			 * iris_inst_put() once the caller is done, so the
			 * instance cannot be freed by a concurrent close().
			 */
			kref_get(&inst->kref);
			mutex_unlock(&core->lock);
			return inst;
		}
	}

	mutex_unlock(&core->lock);
	return NULL;
}

int iris_check_core_mbpf(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	struct iris_inst *instance;
	u32 total_mbpf = 0;

	mutex_lock(&core->lock);
	list_for_each_entry(instance, &core->instances, list)
		total_mbpf += iris_get_mbpf(instance);
	mutex_unlock(&core->lock);

	if (total_mbpf > core->iris_platform_data->max_core_mbpf)
		return -ENOMEM;

	return 0;
}

int iris_check_core_mbps(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	struct iris_inst *instance;
	u64 total_mbps_q16 = 0;
	u32 frame_rate, operating_rate;

	mutex_lock(&core->lock);
	list_for_each_entry(instance, &core->instances, list) {
		frame_rate = instance->frame_rate_q16 ? instance->frame_rate_q16 :
								instance->frame_rate << 16;
		operating_rate = instance->operating_rate_q16 ? instance->operating_rate_q16 :
								instance->operating_rate << 16;
		total_mbps_q16 += (u64)iris_get_mbpf(instance) * max(frame_rate, operating_rate);
	}
	mutex_unlock(&core->lock);

	if (total_mbps_q16 > ((u64)core->iris_platform_data->max_core_mbps << 16))
		return -ENOMEM;

	return 0;
}

bool is_rotation_90_or_270(struct iris_inst *inst)
{
	return inst->fw_caps[ROTATION].value == 90 ||
		inst->fw_caps[ROTATION].value == 270;
}
