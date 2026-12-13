// SPDX-License-Identifier: BSD-3-Clause-Clear
static void run(struct ath11k_base *ab, u32 id, u32 *data, size_t len,
		int counter)
{
	struct sk_buff skb = { data, len };
	struct ath11k ar = { ab };
	struct ieee80211_hw hw = { &ar };
	u64 before[ATH11K_TWT_STATS_LEN], after[ATH11K_TWT_STATS_LEN];

	ath11k_mac_op_get_et_stats(&hw, NULL, NULL, before);
	ath11k_wmi_twt_event(ab, &skb, id);
	ath11k_mac_op_get_et_stats(&hw, NULL, NULL, after);
	for (int i = 0; i < ATH11K_TWT_STATS_LEN; ++i)
		assert(after[i] == before[i] + (i == counter));
}

int main(void)
{
	struct ath11k_base ab = {}, other = {};
	u32 payload[16] = {};
	char names[13][ETH_GSTRING_LEN] = {};
	const char *labels[] = { "enable", "disable", "add", "del", "pause", "resume" };
	unsigned int cases = 0;

	assert(ATH11K_TWT_STATS_LEN == 13);
	assert(ath11k_mac_op_get_et_sset_count(NULL, NULL, ETH_SS_STATS) == 13);
	assert(ath11k_mac_op_get_et_sset_count(NULL, NULL, ETH_SS_STATS + 1) == 0);
	ath11k_mac_op_get_et_strings(NULL, NULL, ETH_SS_STATS + 1, (u8 *)names);
	assert(!names[0][0]);
	ath11k_mac_op_get_et_strings(NULL, NULL, ETH_SS_STATS, (u8 *)names);
	assert(!strcmp(names[12], "twt_fw_malformed"));
	for (int i = 0; i < 6; i++) {
		u32 id = WMI_TWT_ENABLE_EVENTID + i;
		u32 tag = WMI_TAG_TWT_ENABLE_COMPLETE_EVENT + i;
		int len = i < 2 ? 8 : 20;
		char expected[ETH_GSTRING_LEN];

		for (int j = 0; j < 2; j++) {
			snprintf(expected, sizeof(expected), "twt_fw_%s_%s",
				 labels[i], j ? "other" : "ok");
			assert(!strcmp(names[i * 2 + j], expected));
		}
		for (int j = 0; j < 256; j++) {
			memset(payload, 0xa5, sizeof(payload));
			payload[0] = tag << 16 | len;
			payload[len / 4] = j;
			run(&ab, id, payload, len + 4, i * 2 + !!j);
			payload[len / 4 + 1] = WMI_TAG_ARRAY_STRUCT << 16 | 4;
			run(&ab, id, payload, len + 12, i * 2 + !!j);
			cases += 2;
		}
		for (int n = 0; n < len + 4; n++) {
			run(&ab, id, payload, n, 12);
			cases++;
		}
		for (int n = 0; n < len; n++) {
			payload[0] = tag << 16 | n;
			run(&ab, id, payload, n + 4, 12);
			cases++;
		}
		payload[0] = tag << 16 | len;
		payload[len / 4 + 1] = payload[0];
		run(&ab, id, payload, 2 * (len + 4), 12);
		run(&ab, id, payload, len + 5, 12);
		payload[len / 4 + 1] = (WMI_TAG_TWT_ENABLE_COMPLETE_EVENT +
					 ((i + 1) % 6)) << 16 | len;
		run(&ab, id, payload, 2 * (len + 4), 12);
		run(&ab, id, payload + len / 4 + 1, len + 4, 12);
		cases += 4;
	}
	run(&ab, 0, payload, sizeof(payload), -1);
	for (int i = 0; i < 13; ++i)
		assert(!other.twt_stats[i] && ab.twt_stats[i]);
	printf("TWT: %u firmware records, 13 counters, malformed input and isolation passed\n", cases);
}
