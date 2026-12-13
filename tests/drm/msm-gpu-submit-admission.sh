#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
source_file=${1:?Pass the prepared msm_gpu.c}
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cat >"$work/check.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
struct mutex { bool held; };
struct device { int unused; };
struct platform_device { struct device dev; };
struct dma_fence { unsigned int seqno; };
struct msm_fence_context { unsigned int last_fence; };
struct msm_ringbuffer {
	struct msm_fence_context *fctx;
	unsigned int cur_ctx_seqno;
	int submits, submit_lock;
};
struct msm_context { unsigned int seqno; };
struct msm_gpu_submitqueue { struct msm_context *ctx; };
struct msm_gem_submit {
	struct msm_ringbuffer *ring;
	struct dma_fence *hw_fence;
	struct msm_gpu_submitqueue *queue;
	unsigned int seqno;
	int node;
};
struct msm_gpu;
struct gpu_ops { void (*submit)(struct msm_gpu *, struct msm_gem_submit *); };
struct msm_gpu {
	struct platform_device *pdev;
	struct mutex lock, active_lock;
	struct gpu_ops *funcs;
	unsigned int active_submits;
};
static int resume_error, init_error, pm_refs, init_calls;
static int ring_work, submit_refs, kick_checks, devfreq_starts;
#define WARN_ON(cond) assert(!(cond))
#define spin_lock_irqsave(lock, flags) do { (void)(lock); (flags) = 0; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { (void)(lock); (void)(flags); } while (0)
static bool mutex_is_locked(struct mutex *lock) { return lock->held; }
static void mutex_lock(struct mutex *lock) { assert(!lock->held); lock->held = true; }
static void mutex_unlock(struct mutex *lock) { assert(lock->held); lock->held = false; }
static int pm_runtime_resume_and_get(struct device *device) {
	assert(device);
	if (!resume_error) ++pm_refs;
	return resume_error;
}
static void pm_runtime_get(struct device *device) { assert(device); ++pm_refs; }
static void pm_runtime_put(struct device *device) { assert(device && pm_refs > 0); --pm_refs; }
static int msm_gpu_hw_init(struct msm_gpu *gpu) {
	assert(gpu->lock.held && pm_refs);
	++init_calls;
	return init_error;
}
static void msm_fence_init(struct dma_fence *fence, struct msm_fence_context *ctx) {
	fence->seqno = ++ctx->last_fence;
}
static void msm_gem_submit_get(struct msm_gem_submit *submit) { assert(submit); ++submit_refs; }
static void list_add_tail(int *node, int *head) { assert(node && head && node != head); ++*head; }
static void msm_devfreq_active(struct msm_gpu *gpu) { assert(gpu->active_lock.held); ++devfreq_starts; }
static void hangcheck_timer_reset(struct msm_gpu *gpu) { assert(gpu->active_submits); ++kick_checks; }
static void submit_command(struct msm_gpu *gpu, struct msm_gem_submit *submit) {
	assert(gpu->lock.held && pm_refs == 2 && submit->seqno == 21);
	++ring_work;
}
C
sed -n '/^int msm_gpu_submit(/,/^}/p' "$source_file" >>"$work/check.c"
cat >>"$work/check.c" <<'C'
int main(void)
{
	struct platform_device pdev = {};
	struct gpu_ops ops = {.submit = submit_command};
	struct msm_gpu gpu = {.pdev = &pdev, .lock = {true}, .funcs = &ops};
	struct msm_context context = {.seqno = 9};
	struct msm_gpu_submitqueue queue = {.ctx = &context};
	struct msm_fence_context fctx = {.last_fence = 20};
	struct msm_ringbuffer ring = {.fctx = &fctx};
	struct dma_fence fence = {};
	struct msm_gem_submit submit = {.ring = &ring, .hw_fence = &fence, .queue = &queue};

	resume_error = -ETIMEDOUT;
	assert(msm_gpu_submit(&gpu, &submit) == resume_error);
	assert(!init_calls && !pm_refs && !ring.submits && !gpu.active_submits);
	assert(!fence.seqno && fctx.last_fence == 20 && !ring_work);
	resume_error = 0;
	init_error = -EIO;
	assert(msm_gpu_submit(&gpu, &submit) == init_error);
	assert(init_calls == 1 && !pm_refs && !ring.submits && !gpu.active_submits);
	assert(!fence.seqno && fctx.last_fence == 20 && !ring_work);
	assert(!kick_checks && !submit_refs && !devfreq_starts);
	init_error = 0;
	assert(!msm_gpu_submit(&gpu, &submit));
	assert(init_calls == 2 && pm_refs == 1 && ring.submits == 1 && gpu.active_submits == 1);
	assert(fctx.last_fence == 21 && ring.cur_ctx_seqno == 9 && ring_work == 1);
	assert(kick_checks == 1 && submit_refs == 1 && devfreq_starts == 1);
	return 0;
}
C
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    "$work/check.c" -o "$work/check"
"$work/check"
printf '%s\n' 'GPU admission passed runtime resume failure, initialization failure and the next successful submission.'
