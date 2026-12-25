// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/ktime.h>
#include <linux/pm_opp.h>
#include <linux/pm_runtime.h>
#include <media/v4l2-mem2mem.h>

#include "iris_buffer.h"
#include "iris_instance.h"
#include "iris_power.h"
#include "iris_resources.h"
#include "iris_utils.h"
#include "iris_vpu_common.h"

static u32 iris_calc_bw(struct iris_inst *inst, struct icc_vote_data *data)
{
	const struct bw_info *bw_tbl = NULL;
	struct iris_core *core = inst->core;
	u32 num_rows, i, mbs, mbps;
	u32 icc_bw = 0;

	mbs = DIV_ROUND_UP(data->height, 16) * DIV_ROUND_UP(data->width, 16);
	mbps = mbs * data->fps;
	if (mbps == 0)
		goto exit;

	bw_tbl = core->iris_platform_data->bw_tbl_dec;
	num_rows = core->iris_platform_data->bw_tbl_dec_size;

	for (i = 0; i < num_rows; i++) {
		if (i != 0 && mbps > bw_tbl[i].mbs_per_sec)
			break;

		icc_bw = bw_tbl[i].bw_ddr;
	}

exit:
	return icc_bw;
}

static bool iris_keep_decoder_bw(u64 queued_ns, u64 now_ns)
{
	/*
	 * A serial decoder can requeue CAPTURE after each completed input.
	 * Cover that short gap with two default frame periods. An active
	 * peer still drops this instance's vote on the first update after
	 * expiry. With no peer, runtime suspend clears the hardware vote.
	 */
	return queued_ns && now_ns >= queued_ns &&
	       now_ns - queued_ns <= 2 * NSEC_PER_SEC / DEFAULT_FPS;
}

static int iris_set_interconnects(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	struct iris_inst *instance;
	u64 total_bw_ddr = 0;
	u64 now_ns;
	int ret;

	mutex_lock(&core->lock);
	now_ns = ktime_get_ns();
	list_for_each_entry(instance, &core->instances, list) {
		if (!instance->max_input_data_size &&
		    !iris_keep_decoder_bw(READ_ONCE(instance->last_uhd_vp9_input_ns),
					  now_ns))
			continue;

		total_bw_ddr += instance->power.icc_bw;
	}

	ret = iris_set_icc_bw(core, total_bw_ddr);

	mutex_unlock(&core->lock);

	return ret;
}

static int iris_vote_interconnects(struct iris_inst *inst)
{
	struct icc_vote_data *vote_data = &inst->icc_data;
	struct v4l2_format *inp_f = inst->fmt_src;

	vote_data->width = inp_f->fmt.pix_mp.width;
	vote_data->height = inp_f->fmt.pix_mp.height;
	vote_data->fps = DEFAULT_FPS;
	if (inst->domain == DECODER && inst->operating_rate)
		vote_data->fps = max(inst->frame_rate, inst->operating_rate);

	inst->power.icc_bw = iris_calc_bw(inst, vote_data);

	return iris_set_interconnects(inst);
}

static int iris_set_clocks(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	struct iris_inst *instance;
	u64 freq = 0;
	int ret;

	mutex_lock(&core->lock);
	list_for_each_entry(instance, &core->instances, list) {
		if (!instance->max_input_data_size)
			continue;

		freq += instance->power.min_freq;
	}

	core->power.clk_freq = freq;
	ret = iris_opp_set_rate(core->dev, freq);
	mutex_unlock(&core->lock);

	return ret;
}

static u64 iris_serial_decoder_rate(struct iris_inst *inst, unsigned int queued, u64 freq)
{
	struct v4l2_pix_format_mplane *f = &inst->fmt_src->fmt.pix_mp;
	unsigned long rate = min_t(u64, freq, ULONG_MAX);
	struct dev_pm_opp *opp;

	if (inst->core->iris_platform_data != &sm7675_data || inst->domain != DECODER ||
	    queued != 1 || !inst->operating_rate ||
	    NUM_MBS_PER_FRAME(f->height, f->width) < NUM_MBS_PER_FRAME(2160, 3840))
		return freq;

	/* A serial UHD client needs service-time headroom before its next input. */
	opp = dev_pm_opp_find_freq_ceil(inst->core->dev, &rate);
	if (IS_ERR(opp))
		return freq;
	dev_pm_opp_put(opp);
	if (rate == ULONG_MAX)
		return freq;
	rate++;
	opp = dev_pm_opp_find_freq_ceil(inst->core->dev, &rate);
	if (IS_ERR(opp))
		return freq;
	dev_pm_opp_put(opp);
	return rate;
}

static int iris_scale_clocks(struct iris_inst *inst)
{
	const struct vpu_ops *vpu_ops = inst->core->iris_platform_data->vpu_ops;
	struct v4l2_m2m_ctx *m2m_ctx = inst->m2m_ctx;
	struct v4l2_m2m_buffer *buffer, *n;
	struct iris_buffer *buf;
	unsigned int queued = 0;
	size_t data_size = 0;

	v4l2_m2m_for_each_src_buf_safe(m2m_ctx, buffer, n) {
		buf = to_iris_buffer(&buffer->vb);
		data_size = max(data_size, buf->data_size);
		queued++;
	}

	inst->max_input_data_size = data_size;
	if (!inst->max_input_data_size)
		return 0;

	inst->power.min_freq = vpu_ops->calc_freq(inst, inst->max_input_data_size);
	inst->power.min_freq = iris_serial_decoder_rate(inst, queued, inst->power.min_freq);

	return iris_set_clocks(inst);
}

int iris_scale_power(struct iris_inst *inst)
{
	struct iris_core *core = inst->core;
	int ret;

	if (pm_runtime_suspended(core->dev)) {
		ret = pm_runtime_resume_and_get(core->dev);
		if (ret < 0)
			return ret;

		pm_runtime_put_autosuspend(core->dev);
	}

	ret = iris_scale_clocks(inst);
	if (ret)
		return ret;

	return iris_vote_interconnects(inst);
}
