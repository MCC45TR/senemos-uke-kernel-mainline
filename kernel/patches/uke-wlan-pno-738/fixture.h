// SPDX-License-Identifier: BSD-3-Clause-Clear
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
#define __packed __attribute__((packed))
#define U8_MAX UINT8_MAX
#define U32_MAX UINT32_MAX
#define MSEC_PER_SEC 1000
#define ETH_HLEN 14
#define ETH_ALEN 6
#define BIT(x) (1U << (x))
#define min_t(t, x, y) ((t)(x) < (t)(y) ? (t)(x) : (t)(y))
#define NL80211_SCAN_FLAG_RANDOM_ADDR BIT(3)
#define lockdep_assert_held(x) assert(*(x))
#define ath11k_warn(ab, ...) ((void)(ab))
#define kzalloc_obj(x) (fail_alloc ? NULL : calloc(1, sizeof(x)))
#define kfree(x) free(x)
#define list_for_each_entry(v, h, f) for ((v) = *(h); (v); (v) = (v)->f)

struct cfg80211_pkt_pattern {
	const u8 *mask, *pattern;
	int pattern_len, pkt_offset;
};
struct ethhdr { u8 h_dest[6], h_source[6]; u16 h_proto; } __packed;
struct ieee80211_hdr_3addr {
	u8 prefix[4], addr1[6], addr2[6], addr3[6], seq[2];
} __packed;
struct rfc1042_hdr { u8 prefix[6]; u16 snap_type; } __packed;
struct ssid { u8 ssid[32], ssid_len; };
struct match { struct ssid ssid; s32 rssi_thold; };
struct plan { u32 interval, iterations; };
struct channel { u32 center_freq; };
struct cfg80211_sched_scan_request {
	int n_match_sets, n_ssids, n_scan_plans;
	u32 n_channels, flags, delay;
	struct match match_sets[16];
	struct ssid ssids[16];
	struct plan scan_plans[2];
	struct channel *channels[60];
	u8 mac_addr[6], mac_addr_mask[6];
};
struct ath11k { int ab, conf_mutex; struct ath11k_vif *arvifs; };
struct ath11k_vif {
	struct ath11k *ar;
	struct ath11k_vif *list;
	u32 vdev_id;
	bool nlo_enabled;
};
