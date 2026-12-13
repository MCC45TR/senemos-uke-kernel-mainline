#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

struct drm_crtc_state { bool modeset, color_mgmt_changed; void *ctm; };
struct drm_crtc { struct drm_crtc_state *state; };
struct dpu_hw_pcc_cfg { int unused; };
struct dpu_hw_gc_lut { int unused; };
struct dpu_hw_ctl;
struct dpu_hw_dspp;
struct dpu_hw_ctl {
	struct {
		void (*update_pending_flush_dspp)(struct dpu_hw_ctl *, int, int);
	} ops;
};
struct dpu_hw_dspp {
	int idx;
	struct {
		void (*setup_pcc)(struct dpu_hw_dspp *, struct dpu_hw_pcc_cfg *);
		void (*setup_gc)(struct dpu_hw_dspp *, struct dpu_hw_gc_lut *);
	} ops;
};
struct dpu_crtc_mixer {
	struct dpu_hw_ctl *lm_ctl;
	struct dpu_hw_dspp *hw_dspp;
};
struct dpu_crtc_state {
	struct drm_crtc_state base;
	struct dpu_crtc_mixer mixers[2];
	bool keep_scanout, needs_gamma_lut, o82_native_color;
	int num_mixers;
};
struct dpu_kms { int rm; };
static struct dpu_kms kms;
enum { DPU_DSPP_PCC, DPU_DSPP_GC };
static int color_commits, pcc_writes, gamma_writes, flushes, bypasses;
static bool scanout_active, color_fault;

#define _dpu_crtc_get_kms(crtc) (&kms)
#define to_dpu_crtc_state(state) ((struct dpu_crtc_state *)(state))
#define drm_atomic_crtc_needs_modeset(state) ((state)->modeset)
#define of_machine_is_compatible(compatible) true
#define kzalloc_obj(value) calloc(1, sizeof(value))
#define kfree(ptr) free(ptr)
#define _dpu_crtc_get_pcc_coeff(state, config) ((void)(config))
#define _dpu_crtc_get_gc_lut(state, lut) ((void)(lut))
#define dpu_crtc_bypass_mixer_dspp(rm, mixer) (++bypasses)
#define dpu_o82_color_gc(crtc, lut) 0

static int dpu_o82_color_commit(struct drm_crtc *crtc)
{
	struct dpu_crtc_state *state = to_dpu_crtc_state(crtc->state);

	if (!state->o82_native_color || !state->base.modeset)
		return 0;
	color_commits++;
	if (scanout_active) {
		color_fault = true;
		return -EBUSY;
	}
	return 0;
}

static void setup_pcc(struct dpu_hw_dspp *dspp, struct dpu_hw_pcc_cfg *cfg)
{
	(void)dspp;
	(void)cfg;
	pcc_writes++;
}

static void setup_gc(struct dpu_hw_dspp *dspp, struct dpu_hw_gc_lut *cfg)
{
	(void)dspp;
	(void)cfg;
	gamma_writes++;
}

static void flush(struct dpu_hw_ctl *ctl, int dspp, int block)
{
	(void)ctl;
	(void)dspp;
	(void)block;
	flushes++;
}

#include "actual-color.inc"

static void reset_counters(void)
{
	color_commits = pcc_writes = gamma_writes = flushes = bypasses = 0;
	color_fault = false;
}

int main(int argc, char **argv)
{
	struct dpu_hw_ctl ctl = { .ops.update_pending_flush_dspp = flush };
	struct dpu_hw_dspp dspp[] = {
		{ .idx = 0, .ops = { setup_pcc, setup_gc } },
		{ .idx = 1, .ops = { setup_pcc, setup_gc } },
	};
	struct dpu_crtc_state state = {
		.base.modeset = true,
		.mixers = { { &ctl, &dspp[0] }, { &ctl, &dspp[1] } },
		.num_mixers = 2,
		.keep_scanout = true,
		.o82_native_color = true,
	};
	struct drm_crtc crtc = { .state = &state.base };

	(void)argv;
	/* A render-size modeset still sees an active paired video encoder. */
	scanout_active = true;
	_dpu_crtc_setup_cp_blocks(&crtc);
	if (argc > 1) {
		assert(color_commits == 1 && color_fault);
		puts("baseline: live resize attempts paired upload and latches -EBUSY");
		return 0;
	}
	assert(color_commits == 0 && !color_fault && flushes == 0);
	assert(pcc_writes == 0 && gamma_writes == 0);

	/* The real modeset still issues the paired upload with scanout stopped. */
	reset_counters();
	state.keep_scanout = false;
	scanout_active = false;
	_dpu_crtc_setup_cp_blocks(&crtc);
	assert(color_commits == 1 && !color_fault);
	assert(pcc_writes == 2 && gamma_writes == 0 && flushes == 2);

	/* A full modeset with an unexpectedly active encoder remains blocked. */
	reset_counters();
	scanout_active = true;
	_dpu_crtc_setup_cp_blocks(&crtc);
	assert(color_commits == 1 && color_fault && flushes == 0);

	/* Gamma-only updates still reach both DSPPs independently of modesets. */
	reset_counters();
	state.base.modeset = false;
	state.base.color_mgmt_changed = true;
	_dpu_crtc_setup_cp_blocks(&crtc);
	assert(color_commits == 0 && !color_fault);
	assert(pcc_writes == 2 && gamma_writes == 2 && flushes == 4);

	/* A plane-only update leaves all colour resources alone. */
	reset_counters();
	state.base.color_mgmt_changed = false;
	_dpu_crtc_setup_cp_blocks(&crtc);
	assert(color_commits == 0 && flushes == 0);

	/* Unassigned DSPP bypass still runs on ordinary SDR modesets. */
	reset_counters();
	state.base.modeset = true;
	state.o82_native_color = false;
	state.mixers[1].hw_dspp = NULL;
	_dpu_crtc_setup_cp_blocks(&crtc);
	assert(!color_fault && bypasses == 1);
	assert(pcc_writes == 1 && gamma_writes == 1 && flushes == 2);
	puts("candidate: all six colour lifecycle cases passed");
}
