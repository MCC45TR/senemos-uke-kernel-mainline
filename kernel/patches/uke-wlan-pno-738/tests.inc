// SPDX-License-Identifier: BSD-3-Clause-Clear
static int native_offset(int byte)
{
	if (byte < 6)
		return 4 + byte;
	if (byte < 12)
		return 16 + byte - 6;
	return 30 + byte - 12;
}

static void patterns(void)
{
	int cases = 0;
	for (int start = 0; start < ETH_HLEN; start++) {
		for (int len = 1; len <= (int)(WOW_MAX_PATTERN_SIZE - WOW_MAX_REDUCE); len++) {
			u8 m[(WOW_MAX_PATTERN_SIZE + 7) / 8];
			u8 bytes[WOW_MAX_PATTERN_SIZE] = {};
			u8 mask[WOW_MAX_PATTERN_SIZE] = {}, want[WOW_MAX_PATTERN_SIZE] = {};
			u8 *p = malloc(len);
			int base = native_offset(start);
			struct cfg80211_pkt_pattern old = {m, p, len, start};
			struct cfg80211_pkt_pattern new = {mask, bytes, 0, 0};

			assert(p);
			memset(m, 0xb5, sizeof(m));
			for (int j = 0; j < len; j++)
				p[j] = 1 + j;
			ath11k_wow_convert_8023_to_80211(&new, &old);
			assert(new.pkt_offset == base);
			assert(new.pattern_len == native_offset(start + len - 1) + 1 - base);
			for (int j = 0; j < len; j++) {
				int pos = native_offset(start + j) - base;
				assert(bytes[pos] == p[j]);
				want[pos] = (m[j / 8] & BIT(j % 8)) ? 0xff : 0;
			}
			assert(!memcmp(mask, want, sizeof(mask)));
			free(p);
			cases++;
		}
	}
	printf("native wake patterns: %d offsets and lengths passed\n", cases);
}

int main(void)
{
	struct ath11k ar = {.conf_mutex = 1};
	struct ath11k_vif b = {.ar = &ar, .vdev_id = 3};
	struct ath11k_vif a = {.ar = &ar, .list = &b, .vdev_id = 1};
	struct channel channel = {5180};
	struct cfg80211_sched_scan_request nd = {
		.n_match_sets = 1, .n_channels = 1, .channels = {&channel},
		.n_scan_plans = 1, .scan_plans = {{20, 0}},
		.match_sets = {{.ssid = {{'a'}, 1}, .rssi_thold = -68}},
	};
	struct cfg80211_sched_scan_request bad;

	ar.arvifs = &a;
	patterns();
	assert(!ath11k_wow_nlo_cleanup(&ar));
	assert(!stops[1] && !stops[3]);
#define REJECT(field, val) do { \
	bad = nd; bad.field = val; \
	assert(ath11k_vif_wow_set_nlo(&a, &bad) == -EINVAL); \
	assert(!a.nlo_enabled && !starts[1]); \
} while (0)
	REJECT(n_match_sets, 0);
	REJECT(n_match_sets, 257);
	REJECT(n_channels, 61);
	REJECT(match_sets[0].ssid.ssid_len, 0);
	REJECT(match_sets[0].ssid.ssid_len, 33);
	REJECT(n_scan_plans, 0);
	REJECT(n_scan_plans, 3);
	REJECT(scan_plans[0].interval, 0);
	REJECT(scan_plans[0].interval, U32_MAX / 1000 + 1);
	for (u32 i = 0; i <= UINT16_MAX; ++i) {
		struct wmi_pno_scan_req req = {};

		nd.delay = i;
		assert(!ath11k_wmi_pno_check_and_convert(&ar, 1, &nd, &req));
		assert(req.delay_start_time == i * 1000);
	}
	REJECT(delay, U32_MAX / 1000 + 1);
	REJECT(delay, U32_MAX);
	nd.delay = U32_MAX / 1000;
	nd.n_scan_plans = 2;
	nd.scan_plans[1].interval = 60;
	REJECT(scan_plans[0].iterations, 0);
	REJECT(scan_plans[0].iterations, 256);
	nd.scan_plans[0].iterations = 255;
	REJECT(scan_plans[1].interval, U32_MAX);
	fail_alloc = true;
	assert(ath11k_vif_wow_set_nlo(&a, &nd) == -ENOMEM && !a.nlo_enabled);
	fail_alloc = false;
	fail_vdev = 1;
	assert(ath11k_vif_wow_set_nlo(&a, &nd) == -EIO && !a.nlo_enabled);
	assert(!ath11k_wow_nlo_cleanup(&ar) && !stops[1]);
	fail_vdev = -1;
	assert(!ath11k_vif_wow_set_nlo(&a, &nd) && a.nlo_enabled);
	assert(last.fast_scan_period == 20000 && last.fast_scan_max_cycles == 255);
	assert(last.delay_start_time == (U32_MAX / 1000) * 1000);
	puts("PNO delay: 65537 valid values and two overflow refusals passed");
	assert(last.slow_scan_period == 60000 && last.do_passive_scan);
	assert(last.a_networks[0].channels[0] == 5180);
	assert(ath11k_vif_wow_set_nlo(&a, &nd) == -EBUSY && starts[1] == 2);
	nd.n_scan_plans = 1;
	nd.scan_plans[0].iterations = 0;
	nd.n_ssids = 1;
	nd.ssids[0] = nd.match_sets[0].ssid;
	assert(!ath11k_vif_wow_set_nlo(&b, &nd) && b.nlo_enabled);
	assert(last.slow_scan_period == 20000 && last.fast_scan_max_cycles == 1);
	assert(!last.do_passive_scan && last.a_networks[0].bcast_nw_type == BCAST_HIDDEN);
	fail_vdev = 1;
	assert(ath11k_wow_nlo_cleanup(&ar) == -EIO);
	assert(a.nlo_enabled && !b.nlo_enabled && stops[1] == 1 && stops[3] == 1);
	fail_vdev = -1;
	fail_alloc = true;
	assert(ath11k_wow_nlo_cleanup(&ar) == -ENOMEM && a.nlo_enabled);
	fail_alloc = false;
	assert(!ath11k_wow_nlo_cleanup(&ar) && !a.nlo_enabled);
	assert(!ath11k_wow_nlo_cleanup(&ar) && stops[1] == 2 && stops[3] == 1);
	puts("PNO request validation, per-vdev commit, unwind and retry passed");
}
