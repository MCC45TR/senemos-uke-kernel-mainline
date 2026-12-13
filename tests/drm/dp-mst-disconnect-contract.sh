#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
driver=${1:?Pass prepared drm_dp_mst_topology.c}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum { DRM_DP_SIDEBAND_TX_QUEUED, DRM_DP_SIDEBAND_TX_SENT,
       DRM_DP_SIDEBAND_TX_TIMEOUT };
struct list_head { struct list_head *next, *prev; };
struct drm_dp_mst_branch { int unused; };
struct drm_dp_sideband_msg_tx {
	struct list_head next;
	struct drm_dp_mst_branch *dst;
	int state;
};
struct drm_dp_mst_topology_mgr {
	int qlock, tx_waitq;
	bool mst_state;
	struct list_head tx_msg_downq;
};
static unsigned int sends;

#define READ_ONCE(v) (v)
#define drm_debug_enabled(...) false
#define drm_dbg_printer(...) ((struct drm_printer){0})
#define drm_dp_mst_dump_sideband_msg_tx(p, tx) ((void)(p), (void)(tx))
struct drm_printer { int unused; };

static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static void wake_up_all(int *waitq) { ++*waitq; }
static void list_del(struct list_head *node)
{
	node->next->prev = node->prev;
	node->prev->next = node->next;
	node->next = node->prev = NULL;
}
static void list_add_tail(struct list_head *node, struct list_head *head)
{
	node->prev = head->prev;
	node->next = head;
	head->prev->next = node;
	head->prev = node;
}
static bool list_is_singular(struct list_head *head)
{
	return head->next != head && head->next == head->prev;
}
#define entry(p, member) ((struct drm_dp_sideband_msg_tx *) \
	((char *)(p) - offsetof(struct drm_dp_sideband_msg_tx, member)))
#define list_for_each_entry_safe(p, n, head, member) \
	for (struct list_head *cur = (head)->next, *next; \
	     cur != (head) && (next = cur->next, (p) = entry(cur, member), \
			       (n) = next == (head) ? NULL : entry(next, member), (void)(n), true); \
	     cur = next)
static void process_single_down_tx_qlock(struct drm_dp_mst_topology_mgr *mgr)
{
	assert(mgr->qlock);
	entry(mgr->tx_msg_downq.next, next)->state = DRM_DP_SIDEBAND_TX_SENT;
	++sends;
}
C
awk '/^static void drm_dp_mst_cancel_down_tx\(/ || /^static void drm_dp_queue_down_tx\(/ {
         printing=1; functions++
     }
     printing { print }
     printing && /^}/ { printing=0; print "" }
     END { if (printing || functions != 2) exit 1 }' "$driver" >> "$work/check.c"
cat >> "$work/check.c" <<'C'
int main(void)
{
	struct drm_dp_mst_topology_mgr mgr = { .mst_state = true };
	struct drm_dp_mst_branch a = {0}, b = {0};
	struct drm_dp_sideband_msg_tx first = { .dst = &a };
	struct drm_dp_sideband_msg_tx second = { .dst = &b };
	struct drm_dp_sideband_msg_tx third = { .dst = &a };
	struct drm_dp_sideband_msg_tx late = { .dst = &a };
	struct drm_dp_sideband_msg_tx new_link = { .dst = &b };
	struct list_head *head = &mgr.tx_msg_downq;

	head->next = head->prev = head;
	drm_dp_queue_down_tx(&mgr, &first);
	drm_dp_queue_down_tx(&mgr, &second);
	drm_dp_queue_down_tx(&mgr, &third);
	assert(sends == 1 && first.state == DRM_DP_SIDEBAND_TX_SENT);

	drm_dp_mst_cancel_down_tx(&mgr, &b);
	assert(mgr.tx_waitq == 1 && second.state == DRM_DP_SIDEBAND_TX_TIMEOUT);
	assert(head->next == &first.next && head->prev == &third.next);
	assert(first.state == DRM_DP_SIDEBAND_TX_SENT);
	assert(third.state == DRM_DP_SIDEBAND_TX_QUEUED);

	mgr.mst_state = false;
	drm_dp_mst_cancel_down_tx(&mgr, NULL);
	assert(mgr.tx_waitq == 2 && head->next == head && head->prev == head);
	assert(first.state == DRM_DP_SIDEBAND_TX_TIMEOUT);
	assert(third.state == DRM_DP_SIDEBAND_TX_TIMEOUT && !mgr.qlock);
	drm_dp_mst_cancel_down_tx(&mgr, NULL);
	drm_dp_queue_down_tx(&mgr, &late);
	assert(mgr.tx_waitq == 2 && sends == 1 && head->next == head);
	assert(late.state == DRM_DP_SIDEBAND_TX_TIMEOUT);

	mgr.mst_state = true;
	drm_dp_queue_down_tx(&mgr, &new_link);
	assert(head->next == &new_link.next && sends == 2 && !mgr.qlock);
	assert(new_link.state == DRM_DP_SIDEBAND_TX_SENT);
	puts("Actual MST queue: branch cancellation, full disconnect, late request rejection and reconnect passed");
}
C
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
	"$work/check.c" -o "$work/check"
"$work/check"
