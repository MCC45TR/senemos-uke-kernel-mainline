/* SPDX-License-Identifier: GPL-2.0-only */
struct platform {
	const struct bw_info *bw_tbl_dec;
	unsigned int bw_tbl_dec_size;
};
static const struct platform sm7675_data = {
	iris_bw_table_dec_vpu3x, sizeof(iris_bw_table_dec_vpu3x) / sizeof(struct bw_info),
};
struct iris_core { const struct platform *iris_platform_data; };
struct format { struct { struct { u32 pixelformat; } pix_mp; } fmt; };
struct iris_inst {
	struct iris_core *core;
	unsigned int domain, codec, operating_rate;
	struct format *fmt_dst;
};
static const struct platform_inst_caps *iris_get_inst_caps(struct iris_inst *inst, u32 codec)
{
	assert(inst->core->iris_platform_data == &sm7675_data);
	assert(inst->domain == DECODER && codec == V4L2_PIX_FMT_VP9);
	return &sm7675_vp9_dec_caps;
}
