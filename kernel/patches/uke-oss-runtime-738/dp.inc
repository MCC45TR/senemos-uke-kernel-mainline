// SPDX-License-Identifier: GPL-2.0-only
static unsigned int get(const char *buf, const char *key)
{
	const char *p = strstr(buf, key);
	assert(p);
	return strtoul(p + strlen(key), NULL, 10);
}
void test_dp_hdr(void);
int main(void)
{
	struct msm_dp_panel panel = {
		.msm_dp_mode.bpp = 30, .dsc.dsc = { 160, 2 }, .dsc_uncorrected = 13,
	};
	struct link link = { .link_params = { 2, 810000 } };
	struct device dev = { .dp = { .link = &link, .panel = &panel } };
	struct msm_dp_display_private *dp = &dev.dp;
	char buf[4096];

	for (unsigned int i = 0; i < 256; i++) {
		dp->msm_dp_display.active_stream_cnt = i & 1;
		dp->msm_dp_display.mst_active = i & 2;
		dp->plugged = i & 4;
		dp->sst_link_unavailable = i & 8;
		dp->link_failed = i & 16;
		panel.hdr_active = i & 32;
		panel.dsc_active = i & 64;
		panel.dsc_counter_valid = i & 128;
		bool sst = (i & 31) == 5;
		bool live = sst || (i & 7) == 7;
		bool dsc = sst && panel.dsc_active;
		bool valid = dsc && panel.dsc_counter_valid;
		ssize_t n = uke_dp_stream_state_show(&dev, NULL, buf);

		assert(n > 0 && n < 4096 && buf[n - 1] == '\n');
		assert(get(buf, " active_streams=") == (i & 1));
		assert(get(buf, " active=") == live);
		assert(get(buf, " rate_khz=") == (live ? 810000 : 0));
		assert(get(buf, " lanes=") == (live ? 2 : 0));
		assert(get(buf, " bpp=") == (sst ? 30 : 0));
		assert(get(buf, " hdr_requested=") == (sst && panel.hdr_active));
		assert(get(buf, " dsc_active=") == dsc);
		assert(get(buf, " dsc_slices=") == (dsc ? 2 : 0));
		assert(get(buf, " dsc_bpp_x16=") == (dsc ? 160 : 0));
		assert(get(buf, " dsc_counter_valid=") == valid);
		assert(get(buf, " dsc_uncorrected=") == (valid ? 13 : 0));
	}
	test_dp_hdr();
	puts("DP stream state: 256 cases passed");
}
