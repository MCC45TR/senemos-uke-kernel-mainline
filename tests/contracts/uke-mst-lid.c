/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define BIT(i) (1U << (i))
#define READ_ONCE(value) (value)
#define DIV_ROUND_UP(num, den) (((num) + (den) - 1) / (den))
#define dfixed_const(num) ((uint32_t)(num) << 12)
#define DRM_MODE_CONNECTOR_DSI 16
#define MSM_DP_MST_8B10B_PAYLOAD_SLOTS 63

typedef struct { uint32_t full; } fixed20_12;
struct msm_dp { bool mst_lid_closed; };
struct msm_dp_dsc_config { uint16_t bpp; };
struct drm_connector_state { void *crtc; };
struct drm_connector {
	int connector_type;
	struct drm_connector_state *state;
	struct drm_connector_state *next;
};
struct drm_device {
	struct drm_connector **connectors;
	unsigned int count;
};
struct drm_atomic_commit { struct drm_device *dev; };
struct drm_connector_list_iter {
	struct drm_device *dev;
	unsigned int index;
};

static void drm_connector_list_iter_begin(struct drm_device *dev,
					 struct drm_connector_list_iter *iter)
{
	iter->dev = dev;
	iter->index = 0;
}

#define drm_for_each_connector_iter(conn, iter)					\
	for (; (iter)->index < (iter)->dev->count &&				\
	       ((conn) = (iter)->dev->connectors[(iter)->index]); (iter)->index++)

static void drm_connector_list_iter_end(struct drm_connector_list_iter *iter)
{
	assert(iter->dev != NULL);
}

static struct drm_connector_state *
drm_atomic_get_new_connector_state(struct drm_atomic_commit *state,
				   struct drm_connector *conn)
{
	assert(state->dev != NULL);
	return conn->next;
}

#include "lid-selection.inc"

int main(void)
{
	fixed20_12 hbr3_x2 = { .full = dfixed_const(30) };
	struct msm_dp_mst_lid_stream target[] = {
		{ .pbn = { 0, 0, 727 }, .blocks = 2 },
		{ .pbn = { 1073, 1099, 367 }, .blocks = 1 },
	};
	struct msm_dp_mst_lid_stream reversed[] = { target[1], target[0] };
	struct msm_dp dp = {};
	struct drm_connector_state panel_on = { .crtc = &dp }, panel_off = {};
	struct drm_connector panel = {
		.connector_type = DRM_MODE_CONNECTOR_DSI,
		.state = &panel_on,
	};
	struct drm_connector *connectors[] = { &panel };
	struct drm_device drm = { .connectors = connectors, .count = 1 };
	struct drm_atomic_commit commit = { .dev = &drm };

	assert(!msm_dp_mst_lid_allows_dsc(&dp, &commit));
	dp.mst_lid_closed = true;
	assert(!msm_dp_mst_lid_allows_dsc(&dp, &commit));
	panel.next = &panel_off;
	assert(msm_dp_mst_lid_allows_dsc(&dp, &commit));
	dp.mst_lid_closed = false;
	assert(!msm_dp_mst_lid_allows_dsc(&dp, &commit));
	dp.mst_lid_closed = true;
	drm.count = 0;
	assert(!msm_dp_mst_lid_allows_dsc(&dp, &commit));

	assert(msm_dp_mst_lid_cost(target, 2, 0, hbr3_x2) == -ENOSPC);
	assert(msm_dp_mst_lid_cost(target, 2, BIT(0), hbr3_x2) == 2);
	assert(msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 3, 0) == BIT(0));
	assert(msm_dp_mst_lid_dsc_choice(reversed, 2, hbr3_x2, 3, 0) == BIT(1));
	assert(!msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 1, 0));
	assert(msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 3, BIT(BIT(0))) == 3);
	target[1].pbn[MSM_DP_MST_RAW_FEC] = 1170;
	assert(msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 3, 0) == 3);
	assert(!msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 2, 0));
	target[0].pbn[MSM_DP_MST_DSC] = 0;
	assert(!msm_dp_mst_lid_dsc_choice(target, 2, hbr3_x2, 3, 0));
	target[0].pbn[MSM_DP_MST_RAW] = 528;
	assert(msm_dp_mst_lid_cost(target, 2, 0, hbr3_x2) == 0);

	puts("Lid/DSI gate, minimum DSC blocks, stream order, slot and decoder limits passed");
}
