// SPDX-License-Identifier: BSD-3-Clause-Clear
typedef uint64_t u64;
struct ath11k_base { u64 twt_stats[ATH11K_TWT_STATS_LEN]; };
struct sk_buff { void *data; size_t len; };
struct ath11k { struct ath11k_base *ab; };
struct ieee80211_hw { struct ath11k *priv; };
struct ieee80211_vif;
struct ethtool_stats;
#define ETH_GSTRING_LEN 32
#define ETH_SS_STATS 1
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define atomic64_inc(p) (++*(p))
#define atomic64_read(p) (*(p))
#define GENMASK(h, l) ((UINT32_MAX >> (31 - (h))) & (UINT32_MAX << (l)))
#define FIELD_GET(m, v) (((v) & (m)) >> __builtin_ctz(m))
#define ath11k_err(ab, ...) do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#define ath11k_warn(ab, ...) ((void)(ab))
static const struct { size_t min_len; } wmi_tlv_policies[WMI_TAG_MAX] = {
	[WMI_TAG_TWT_ADD_DIALOG_COMPLETE_EVENT] = { sizeof(struct wmi_twt_add_dialog_event) },
};
