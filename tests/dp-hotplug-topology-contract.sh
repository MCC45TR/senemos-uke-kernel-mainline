#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
topology=${1:?Pass prepared drm_dp_mst_topology.c}
display=${2:?Pass prepared dp_display.c}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
enum { DP_MSTM_CTRL = 0x111, DP_MST_EN = 1, DP_UP_REQ_EN = 2,
       DP_UPSTREAM_IS_SRC = 4, DP_LTTPR_COMMON_CAP_SIZE = 8 };
struct drm_dp_aux { const char *name; };
struct drm_dp_mst_topology_mgr;
struct drm_dp_mst_branch { unsigned int refs; struct drm_dp_mst_topology_mgr *mgr; };
struct drm_dp_mst_topology_mgr {
	int lock;
	bool mst_state, payload_id_table_cleared, reset_rx_state;
	struct drm_dp_aux *aux;
	void *dev;
	struct drm_dp_mst_branch *mst_primary;
	u8 dpcd[16];
};
struct msm_dp_link { u8 lttpr_common_caps[DP_LTTPR_COMMON_CAP_SIZE]; };
struct msm_dp_display_private { struct drm_dp_aux *aux; struct msm_dp_link *link; };

enum { FAIL_READ = 1, FAIL_ALLOC, FAIL_WRITE };
static struct drm_dp_mst_branch branch;
static struct drm_dp_mst_topology_mgr *owner;
static int fault, probes, resets, cancellations, enable_writes, repeater_reads, repeater_inits;
static bool repeater_partial;

#define WRITE_ONCE(v, x) ((v) = (x))
#define WARN_ON(cond) assert(!(cond))
#define drm_dbg_kms(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static int drm_dp_read_dpcd_caps(struct drm_dp_aux *aux, u8 *caps)
{
	assert(owner->lock && aux == owner->aux && !owner->mst_state && !owner->mst_primary);
	caps[0] = 0x14;
	return fault == FAIL_READ ? -EIO : 0;
}
static struct drm_dp_mst_branch *drm_dp_add_mst_branch_device(int lct, const u8 *rad)
{
	assert(lct == 1 && !rad && !branch.refs && !owner->mst_state);
	if (fault == FAIL_ALLOC)
		return NULL;
	branch.refs = 1;
	return &branch;
}
static int drm_dp_dpcd_write_byte(struct drm_dp_aux *aux, int reg, u8 value)
{
	assert(aux == owner->aux && reg == DP_MSTM_CTRL);
	assert(owner->lock && !owner->mst_state && !owner->mst_primary);
	if (!value)
		return 1;
	assert(value == (DP_MST_EN | DP_UP_REQ_EN | DP_UPSTREAM_IS_SRC));
	++enable_writes;
	return fault == FAIL_WRITE ? -EIO : 1;
}
static void drm_dp_dpcd_clear_payload(struct drm_dp_aux *aux)
{
	assert(aux == owner->aux && owner->lock && !owner->mst_state && !owner->mst_primary);
	++resets;
}
static void drm_dp_mst_topology_get_mstb(struct drm_dp_mst_branch *dst)
{
	assert(dst == owner->mst_primary && dst->refs == 1);
	++dst->refs;
}
static void drm_dp_mst_queue_probe_work(struct drm_dp_mst_topology_mgr *mgr)
{
	assert(mgr == owner && mgr->lock && mgr->mst_state && mgr->mst_primary == &branch);
	assert(branch.refs == 2);
	++probes;
}
static void drm_dp_mst_cancel_down_tx(struct drm_dp_mst_topology_mgr *mgr,
				      struct drm_dp_mst_branch *only)
{
	assert(mgr == owner && !only && !mgr->mst_state);
	++cancellations;
}
static void drm_dp_mst_topology_put_mstb(struct drm_dp_mst_branch *dst)
{
	assert(dst == &branch && dst->mgr == owner && !owner->lock && dst->refs);
	--dst->refs;
}
static int drm_dp_read_lttpr_common_caps(struct drm_dp_aux *aux, const u8 *dpcd, u8 *caps)
{
	assert(aux == owner->aux && dpcd[0] == 0x14);
	++repeater_reads;
	if (repeater_partial) {
		caps[0] = 0xaa;
		return -ENXIO;
	}
	memset(caps, 2, DP_LTTPR_COMMON_CAP_SIZE);
	return 0;
}
static int drm_dp_lttpr_count(const u8 *caps) { return caps[0]; }
static int drm_dp_lttpr_init(struct drm_dp_aux *aux, int count)
{
	assert(aux == owner->aux && count == 2);
	++repeater_inits;
	return 0;
}
C
awk '/^int drm_dp_mst_topology_mgr_set_mst\(/ { printing=1 }
     printing { print }
     printing && /^}/ { printing=0; found++ }
     END { if (found != 1) exit 1 }' "$topology" >> "$work/check.c"
awk '/^static int msm_dp_display_lttpr_init\(/ { printing=1 }
     printing { print }
     printing && /^}/ { printing=0; found++ }
     END { if (found != 1) exit 1 }' "$display" >> "$work/check.c"
cat >> "$work/check.c" <<'C'
int main(void)
{
	struct drm_dp_aux aux = { .name = "mock" };
	struct drm_dp_mst_topology_mgr mgr = { .aux = &aux };
	struct msm_dp_link link = {0};
	struct msm_dp_display_private dp = { .aux = &aux, .link = &link };
	const u8 empty_caps[DP_LTTPR_COMMON_CAP_SIZE] = {0};
	u8 dpcd[16] = {0x14};

	owner = &mgr;
	for (fault = FAIL_READ; fault <= FAIL_WRITE; ++fault) {
		assert(drm_dp_mst_topology_mgr_set_mst(&mgr, true) < 0);
		assert(!mgr.mst_state && !mgr.mst_primary && !branch.refs && !mgr.lock);
		assert(!probes && !resets);
	}
	fault = 0;
	assert(drm_dp_mst_topology_mgr_set_mst(&mgr, true) == 0);
	assert(mgr.mst_state && mgr.mst_primary == &branch && branch.refs == 1);
	assert(probes == 1 && resets == 1 && enable_writes == 2);
	assert(drm_dp_mst_topology_mgr_set_mst(&mgr, true) == 0);
	assert(probes == 1 && enable_writes == 2);
	assert(drm_dp_mst_topology_mgr_set_mst(&mgr, false) == 0);
	assert(!mgr.mst_state && !mgr.mst_primary && !branch.refs && cancellations == 1);
	assert(drm_dp_mst_topology_mgr_set_mst(&mgr, true) == 0);
	assert(probes == 2 && enable_writes == 3);

	assert(msm_dp_display_lttpr_init(&dp, dpcd) == 2);
	assert(link.lttpr_common_caps[0] == 2 && repeater_inits == 1);
	repeater_partial = true;
	assert(msm_dp_display_lttpr_init(&dp, dpcd) == 0);
	assert(!memcmp(link.lttpr_common_caps, empty_caps, sizeof(empty_caps)));
	assert(repeater_reads == 2 && repeater_inits == 1);
	puts("Fresh DisplayPort hotplug: failure rollback, MST retry and removal, and stale repeater rejection passed");
}
C
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
	"$work/check.c" -o "$work/check"
"$work/check"
