// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int32_t s32;
typedef uint32_t u32, __le32;
typedef uint8_t u8;
#define __packed __attribute__((packed))
#define ETH_ALEN 6
#define BIT(n) (1u << (n))
#define WMI_TLV_TAG 0xffff0000u
#define WMI_TLV_LEN 0x0000ffffu
#define TLV_HDR_SIZE 4
#define FIELD_PREP(m,x) (((u32)(x) << __builtin_ctz(m)) & (m))
#define le32_to_cpu(v) (v)
#define cpu_to_le32(v) ((__le32)(v))
#define min(a,b) ((a) < (b) ? (a) : (b))
#define max(a,b) ((a) > (b) ? (a) : (b))
#define min_t(t,a,b) min((t)(a), (t)(b))
#define max_t(t,a,b) max((t)(a), (t)(b))
#define clamp_t(t,a,b,c) min_t(t, max_t(t,a,b), c)
#define ether_addr_equal_unaligned(a,b) (memcmp((a),(b),6) == 0)
#define ether_addr_copy(a,b) memcpy(a,b,6)
#include "wmi-ids.inc"
#include "types.inc"
_Static_assert(WMI_RSSI_BREACH_MONITOR_CONFIG_CMDID == 0x1d00f, "Cliffs command");
_Static_assert(WMI_RSSI_BREACH_EVENTID == 0x1d014, "Cliffs event");
_Static_assert(WMI_TAG_RSSI_BREACH_MONITOR_CONFIG == 404 && WMI_TAG_RSSI_BREACH_EVENT == 405, "Cliffs TLVs");
_Static_assert(sizeof(struct wmi_rssi_breach_cmd) == 56 && sizeof(struct wmi_rssi_breach_event) == 24, "Cliffs layout");
enum { WMI_TLV_SERVICE_HW_DB2DBM_CONVERSION_SUPPORT, IEEE80211_VIF_SUPPORTS_CQM_RSSI,
       NL80211_CQM_RSSI_THRESHOLD_EVENT_LOW, NL80211_CQM_RSSI_THRESHOLD_EVENT_HIGH, GFP_KERNEL };
struct sk_buff { void *data; };
struct ath11k_base {
	bool svc_map;
	struct { u32 sequence, started, notified, rearmed, stopped, failed; } cqm;
};
struct ath11k_pdev_wmi { struct ath11k_base *wmi_ab; };
struct ath11k { struct ath11k_base *ab; struct ath11k_pdev_wmi *wmi; };
struct ieee80211_vif { int driver_flags; struct { s32 cqm_rssi_thold; u32 cqm_rssi_hyst; } bss_conf; };
struct ath11k_vif { struct ath11k *ar; struct ieee80211_vif *vif; struct ath11k_cqm cqm; bool is_up; u32 vdev_id; u8 bssid[6]; };
static struct wmi_rssi_breach_cmd wire;
static struct sk_buff skb = { &wire };
static int locked, direction, reported, sends, freed, warnings;
static bool nomem, fail_send;
#define test_bit(bit, map) (map)
#define atomic_inc_return(v) (++*(v))
#define atomic_inc(v) (++*(v))
#define spin_lock_bh(l) do { assert(!locked); locked = 1; } while (0)
#define spin_unlock_bh(l) do { assert(locked); locked = 0; } while (0)
#define lockdep_assert_held(l) ((void)0)
#define ath11k_warn(...) (warnings++)
static struct sk_buff *ath11k_wmi_alloc_skb(struct ath11k_base *ab, size_t n)
{
	assert(ab->svc_map && n == sizeof(wire) && !locked);
	memset(&wire, 0, sizeof(wire));
	return nomem ? NULL : &skb;
}
static int ath11k_wmi_cmd_send(struct ath11k_pdev_wmi *w, struct sk_buff *s, u32 cmd)
{
	assert(!locked && w && s == &skb && cmd == 0x1d00f);
	sends++;
	return fail_send ? -EIO : 0;
}
static void dev_kfree_skb(struct sk_buff *s) { assert(s == &skb); freed++; }
static void ieee80211_cqm_rssi_notify(struct ieee80211_vif *v, int d, int r, int g)
{
	assert(!locked && v && g == GFP_KERNEL);
	direction = d;
	reported = r;
}
#include "cqm.inc"
int main(void)
{
	struct ath11k_base ab = {.svc_map = true};
	struct ath11k_pdev_wmi w = {&ab};
	struct ath11k ar = {&ab, &w};
	struct ieee80211_vif v = {0, {-65, 4}};
	struct ath11k_vif av = {.ar = &ar, .vif = &v, .vdev_id = 4, .bssid = {2,3,4,5,6,7}};
	struct wmi_rssi_breach_event e = {.vdev_id = 4, .bitmap = BIT(3), .rssi = (u32)-45};
	struct ath11k_cqm *c = &av.cqm;
	s32 lo, hi;
	ath11k_mac_cqm_update(&av, true, false);
	assert(!sends);
	v.driver_flags = IEEE80211_VIF_SUPPORTS_CQM_RSSI;
	ath11k_mac_cqm_update(&av, true, false);
	assert(!sends);
	av.is_up = true;
	ab.cqm.sequence = UINT32_MAX;
	ath11k_mac_cqm_update(&av, true, false);
	assert(sends == 1 && ab.cqm.started == 1 && wire.request == 1 && wire.vdev_id == 4);
	assert(wire.tlv_header == ((404u << 16) | 52u) && wire.enabled == 9 && wire.max_reports == 1);
	assert(wire.low[0] == (u32)-66 && wire.high[0] == (u32)-64 && !wire.low[1] && !wire.high[2]);
	assert(!wire.reenable_low && !wire.reenable_high && !wire.min_interval);
	/* Fitted WCN6750 reports zero instead of echoing request 1. */
	{
		struct ath11k_cqm fitted = *c;
		struct wmi_rssi_breach_event sample = e;
		fitted.low = -71;
		fitted.high = -69;
		sample.request = 0;
		sample.rssi = (u32)-44;
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		memcpy(sample.bssid.addr, av.bssid, 6);
		sample.request = 2;
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		sample.request = 0;
		sample.bitmap = BIT(0);
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		sample.bitmap = BIT(3);
		sample.rssi = (u32)-70;
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		sample.rssi = (u32)-44;
		assert(ath11k_cqm_take_event(&fitted, &sample));
		assert(fitted.pending && fitted.last == -44);
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		fitted.pending = false;
		fitted.high = -39;
		assert(!ath11k_cqm_take_event(&fitted, &sample));
		sample.bitmap = BIT(0);
		sample.rssi = (u32)-74;
		assert(ath11k_cqm_take_event(&fitted, &sample));
		fitted.pending = false;
		fitted.request = 0;
		assert(!ath11k_cqm_take_event(&fitted, &sample));
	}
	e.request = c->request;
	assert(!ath11k_cqm_take_event(c, &e));
	memcpy(e.bssid.addr, av.bssid, 6);
	e.bitmap = BIT(3) | BIT(0);
	assert(!ath11k_cqm_take_event(c, &e));
	e.bitmap = BIT(3);
	assert(ath11k_cqm_take_event(c, &e));
	assert(!ath11k_cqm_take_event(c, &e));
	ath11k_mac_cqm_update(&av, true, true);
	assert(ab.cqm.notified == 1 && ab.cqm.rearmed == 1 && !locked);
	assert(direction == NL80211_CQM_RSSI_THRESHOLD_EVENT_HIGH && reported == -45);
	assert(wire.request != e.request && (s32)wire.high[0] == -40 && (s32)wire.low[0] == -66);
	assert(!ath11k_cqm_take_event(c, &e));
	e.request = c->request;
	assert(!ath11k_cqm_take_event(c, &e));
	e.rssi = (u32)-79;
	e.bitmap = BIT(0);
	assert(ath11k_cqm_take_event(c, &e));
	ath11k_mac_cqm_update(&av, true, true);
	assert(direction == NL80211_CQM_RSSI_THRESHOLD_EVENT_LOW && reported == -79);
	assert(ab.cqm.notified == 2 && ab.cqm.rearmed == 2 && c->low == -84 && c->high == -64);
	e.request = c->request;
	e.rssi = (u32)-90;
	assert(ath11k_cqm_take_event(c, &e));
	ath11k_mac_cqm_update(&av, false, false);
	assert(!c->pending && !c->request && wire.enabled == 0 && wire.request == e.request && !wire.low[0]);
	ath11k_mac_cqm_update(&av, true, true);
	assert(sends == 4 && ab.cqm.notified == 2 && ab.cqm.stopped == 1);
	assert(!ath11k_cqm_take_event(c, &e));
	ab.svc_map = false;
	ath11k_mac_cqm_update(&av, true, false);
	ab.svc_map = true;
	nomem = true;
	ath11k_mac_cqm_update(&av, true, false);
	nomem = false;
	fail_send = true;
	ath11k_mac_cqm_update(&av, true, false);
	assert(!c->request && !c->pending && ab.cqm.failed == 3 && warnings == 3 && freed == 1 && sends == 5);
	assert(ath11k_wmi_config_cqm(&av, 0, -64, -65, true) == -EINVAL);
	assert(ath11k_wmi_config_cqm(&av, 1, -64, -65, true) == -EINVAL);
	for (int t = -127; t < 0; t++)
	for (int r = -127; r <= 0; r++)
	for (unsigned h = 0; h <= 128; h++) {
		ath11k_cqm_window(t, h, r, &lo, &hi);
		assert(lo >= -128 && hi <= 0 && lo < t && hi > t);
		assert(!r || (lo < r && hi > r));
		if (lo >= -127 && r) assert(lo < r - (int)h);
		if (hi < 0 && r) assert(hi > r + (int)h);
	}
	ath11k_cqm_window(INT_MIN, UINT_MAX, -70, &lo, &hi);
	assert(lo == -128 && hi == 0 && !locked);
	puts("PASS CQM ABI, threshold, hysteresis, rearm, disconnect, stale, error, wrap and 2097024 windows");
}
