/* SPDX-License-Identifier: GPL-2.0-only */
int main(void)
{
	struct iris_core core = { &sm7675_data };
	struct platform other = sm7675_data;
	struct format out = { .fmt.pix_mp.pixelformat = V4L2_PIX_FMT_P010 };
	struct iris_inst inst = { &core, DECODER, V4L2_PIX_FMT_VP9, 60, &out };
	struct icc_vote_data data = { .width = 3840, .height = 2160, .fps = 60 };
	const u32 base = 1608000;
	unsigned int fps;

	assert(iris_calc_bw(&inst, &data) == base + 1492992);
	for (fps = 60; fps <= 480; fps++) {
		data.fps = fps;
		assert(iris_calc_bw(&inst, &data) ==
		       base + (24883200ULL * min(fps, 64U) + 999) / 1000);
	}
	data.width = 4096;
	assert(iris_calc_bw(&inst, &data) == base + 1592525);
	data.height = 2176;
	assert(iris_calc_bw(&inst, &data) == base);
	data.width = 3840;
	data.height = 2160;
	data.fps = 0;
	assert(!iris_calc_bw(&inst, &data));
	data.fps = 60;
	core.iris_platform_data = &other;
	assert(iris_calc_bw(&inst, &data) == base);
	core.iris_platform_data = &sm7675_data;
	inst.domain = ENCODER;
	assert(iris_calc_bw(&inst, &data) == base);
	inst.domain = DECODER;
	inst.codec = V4L2_PIX_FMT_HEVC;
	assert(iris_calc_bw(&inst, &data) == base);
	inst.codec = V4L2_PIX_FMT_VP9;
	inst.operating_rate = 0;
	assert(iris_calc_bw(&inst, &data) == base);
	inst.operating_rate = 60;
	out.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
	assert(iris_calc_bw(&inst, &data) == base);
	out.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_QC10C;
	assert(iris_calc_bw(&inst, &data) == base);
	out.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_P010;
	data.width = 1920;
	data.height = 1080;
	/* The shared table rounds the source height up to 68 macroblocks. */
	assert(iris_calc_bw(&inst, &data) == 826000);
	data.width = 0;
	assert(!iris_calc_bw(&inst, &data));
	core.iris_platform_data = &other;
	other.bw_tbl_dec_size = 0;
	data.width = 3840;
	data.height = 2160;
	assert(!iris_calc_bw(&inst, &data));
	puts("iris: UHD VP9 linear traffic, rate bounds and unchanged routes passed");
	return 0;
}
