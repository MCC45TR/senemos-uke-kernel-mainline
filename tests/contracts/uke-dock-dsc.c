/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define MAX_BLOCKS 4
#define LM_0 1
#define LM_2 3
#define LM_3 4
#define PINGPONG_0 1
#define PINGPONG_2 3
#define PINGPONG_MAX 5
#define DSC_0 1
#define DSC_2 3
#define DPU_ERROR(...) ((void)0)
#define DPU_DEBUG(...) ((void)0)
#define DRM_DEBUG_KMS(...) ((void)0)
#define trace_dpu_rm_reserve_lms(...) ((void)0)
#define IS_ERR(pointer) ((uintptr_t)(pointer) >= (uintptr_t)-4095)
#define PTR_ERR(pointer) ((intptr_t)(pointer))

struct msm_display_topology {
	unsigned int num_lm, num_intf, num_dspp, num_dsc, num_cdm;
	bool cwb_enabled;
};

struct dpu_rm {
	bool mixer_blks[4], dsc_blks[4];
};

struct dpu_global_state {
	uint32_t mixer_to_crtc_id[4], pingpong_to_crtc_id[4], dspp_to_crtc_id[4];
	uint32_t dsc_to_crtc_id[4], ctl_to_crtc_id[4], cwb_to_crtc_id[4], cdm_to_crtc_id;
};

static const struct dpu_mdss_cfg {
	unsigned int dspp_count;
} dpu_sm7675_cfg = { 3 }, foreign = { 3 };

struct dpu_kms {
	const struct dpu_mdss_cfg *catalog;
};

struct msm_kms {
	struct dpu_kms dpu;
};

struct msm_drm_private {
	struct msm_kms *kms;
};

struct drm_crtc {
	struct { uint32_t id; } base;
	struct drm_device *dev;
};

struct drm_crtc_state {
	bool mode_changed, connectors_changed, active, enable;
};

struct drm_device {
	struct msm_drm_private *dev_private;
	struct drm_crtc crtcs[3];
};

struct drm_atomic_commit {
	struct drm_device *dev;
	struct dpu_global_state *resources;
	struct drm_crtc_state crtcs[3];
	unsigned int included;
	bool fail_acquire;
};

#define to_dpu_kms(kms) (&(kms)->dpu)
#define drm_for_each_crtc(crtc, drm) \
	for (size_t j = 0; j < ARRAY_SIZE((drm)->crtcs) && \
	     ((crtc) = &(drm)->crtcs[j]); j++)
#define for_each_new_crtc_in_state(state, crtc, entry, i) \
	for ((i) = 0; (i) < ARRAY_SIZE((state)->crtcs); (i)++) \
		if (((state)->included & (1U << (i))) && \
		    ((crtc) = &(state)->dev->crtcs[i]) && ((entry) = &(state)->crtcs[i]))

static struct drm_crtc_state *drm_atomic_get_crtc_state(struct drm_atomic_commit *state,
							struct drm_crtc *crtc)
{
	unsigned int i = crtc - state->dev->crtcs;

	if (state->fail_acquire && i == 1)
		return (void *)(intptr_t)-EDEADLK;
	state->included |= 1U << i;
	return &state->crtcs[i];
}

static struct dpu_global_state *dpu_kms_get_global_state(struct drm_atomic_commit *state)
{
	return state->resources;
}

static bool reserved_by_other(uint32_t *map, int i, uint32_t owner)
{
	return map[i] && map[i] != owner;
}

static bool _dpu_rm_check_lm_and_get_connected_blks(struct dpu_rm *rm,
						    struct dpu_global_state *state,
						    uint32_t owner, int lm, int *pp,
						    int *dspp, struct msm_display_topology *top)
{
	assert(rm->mixer_blks[lm]);
	*pp = lm;
	*dspp = lm;
	return !reserved_by_other(state->mixer_to_crtc_id, lm, owner) &&
	       !reserved_by_other(state->pingpong_to_crtc_id, lm, owner) &&
	       (!top->num_dspp || (lm != 3 && !reserved_by_other(state->dspp_to_crtc_id, lm, owner)));
}

static int _dpu_rm_get_lm_peer(struct dpu_rm *rm, int mixer)
{
	assert(rm->mixer_blks[mixer]);
	return mixer ^ 1;
}

static int _dpu_rm_reserve_ctls(struct dpu_rm *rm, struct dpu_global_state *state,
				uint32_t owner, struct msm_display_topology *top)
{
	assert(rm->mixer_blks[0] && state && owner && top->num_intf);
	return 0;
}

static int _dpu_rm_reserve_cwb_mux_and_pingpongs(struct dpu_rm *rm, struct dpu_global_state *state,
						 uint32_t owner, struct msm_display_topology *top)
{
	assert(rm && state && owner && top);
	return -EINVAL;
}

static int _dpu_rm_reserve_cdm(struct dpu_rm *rm, struct dpu_global_state *state,
			       uint32_t owner, int count)
{
	assert(rm && state && owner && count);
	return -EINVAL;
}

#include "dsc-kernel.inc"

int main(void)
{
	struct dpu_rm rm = { .mixer_blks = { true, true, true, true },
			     .dsc_blks = { true, true, true, false } };
	struct msm_kms kms = { .dpu.catalog = &dpu_sm7675_cfg };
	struct msm_drm_private priv = { &kms };
	struct drm_device dev = { .dev_private = &priv };
	struct dpu_global_state state = {0};
	struct drm_atomic_commit trial = { .dev = &dev, .resources = &state };
	struct msm_display_topology panel = { .num_lm = 2, .num_intf = 2, .num_dsc = 2 };
	struct msm_display_topology pair = { .num_lm = 2, .num_intf = 1, .num_dsc = 2 };
	struct msm_display_topology single = { .num_lm = 1, .num_intf = 1, .num_dsc = 1 };
	struct msm_display_topology raw = { .num_lm = 1, .num_intf = 1 };
	struct drm_crtc *dsi = &dev.crtcs[0], *dp1 = &dev.crtcs[1], *dp2 = &dev.crtcs[2];

	for (size_t i = 0; i < ARRAY_SIZE(dev.crtcs); i++) {
		dev.crtcs[i].base.id = i + 10;
		dev.crtcs[i].dev = &dev;
	}

	for (unsigned int order = 0; order < 2; order++) {
		memset(&state, 0, sizeof(state));
		trial.included = 1;
		trial.crtcs[0] = (struct drm_crtc_state){ .mode_changed = true };
		assert(dpu_rm_reserve(&rm, &state, dsi, &panel) == 0);
		assert(dpu_kms_prepare_resources(&kms, &trial) == 0 && trial.included == 7);
		assert(!state.dsc_to_crtc_id[0] && !state.dsc_to_crtc_id[1]);
		assert(dpu_rm_reserve(&rm, &state, order ? dp1 : dp2, order ? &pair : &single) == 0);
		assert(dpu_rm_reserve(&rm, &state, order ? dp2 : dp1, order ? &single : &pair) == 0);
		assert(state.dsc_to_crtc_id[0] == dp1->base.id && state.dsc_to_crtc_id[1] == dp1->base.id);
		assert(state.dsc_to_crtc_id[2] == dp2->base.id);

		/* Opening with a feasible new external layout returns the pair to DSI. */
		trial.included = 3;
		trial.crtcs[0].enable = true;
		trial.crtcs[1].mode_changed = true;
		assert(dpu_kms_prepare_resources(&kms, &trial) == 0);
		assert(dpu_rm_reserve(&rm, &state, dp1, &raw) == 0);
		assert(dpu_rm_reserve(&rm, &state, dsi, &panel) == 0);
		assert(state.mixer_to_crtc_id[3] == dp1->base.id);
		assert(state.dsc_to_crtc_id[0] == dsi->base.id && state.dsc_to_crtc_id[1] == dsi->base.id);
		assert(state.dsc_to_crtc_id[2] == dp2->base.id);
		trial.crtcs[1].mode_changed = false;
	}

	/* DPMS alone preserves the reservation. A lock retry preserves it as well. */
	const struct dpu_global_state before = state;
	trial.included = 1;
	trial.crtcs[0] = (struct drm_crtc_state){ .enable = true };
	assert(dpu_kms_prepare_resources(&kms, &trial) == 0 && trial.included == 1);
	assert(!memcmp(&state, &before, sizeof(state)));
	trial.crtcs[0].mode_changed = true;
	trial.fail_acquire = true;
	assert(dpu_kms_prepare_resources(&kms, &trial) == -EDEADLK);
	assert(!memcmp(&state, &before, sizeof(state)));
	kms.dpu.catalog = &foreign;
	assert(dpu_kms_prepare_resources(&kms, &trial) == 0);
	assert(!memcmp(&state, &before, sizeof(state)));

	puts("MSM DSC pair and single in both orders, repack on reopen, DPMS retention and lock retry passed");
	return 0;
}
