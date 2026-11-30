// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NATIVE_BYTES (3200 * 2136 * 4)
#define container_of(ptr, type, m) ((type *)((char *)(ptr) - offsetof(type, m)))
#define READ_ONCE(value) (value)
#define ATOMIC_INIT(value) (value)
#define module_param(name, type, mode)
#define MODULE_PARM_DESC(name, desc)
#define drm_dbg_state(dev, ...) ((void)(dev))

typedef int atomic_t;
struct mutex { bool held; };
struct drm_gpuvm { int unused; };
struct drm_gem_object { unsigned int size, vmas, pins, maps; bool mapped; };
struct drm_format_info { int num_planes, cpp[2]; };
struct msm_kms { struct drm_gpuvm *vm; };
struct msm_drm_private { struct msm_kms *kms; };
struct drm_device { struct msm_drm_private *dev_private; };
struct drm_framebuffer {
	struct drm_device *dev;
	const struct drm_format_info *format;
	struct drm_gem_object *obj[2];
	unsigned int width, height;
};
struct msm_framebuffer {
	struct drm_framebuffer base;
	int dirtyfb;
	uint64_t iova[2];
	struct mutex pin_lock;
	atomic_t prepare_count;
	bool uke_vma_retained;
};

#define to_msm_framebuffer(fb) container_of(fb, struct msm_framebuffer, base)

static bool uke_machine = true;
static unsigned int destroyed;
static struct drm_gem_object *refuse_pin;

static bool of_machine_is_compatible(const char *compatible)
{
	return uke_machine && !strcmp(compatible, "xiaomi,uke");
}

static bool atomic_add_unless(atomic_t *counter, int delta, int limit)
{
	if (*counter == limit)
		return false;
	*counter += delta;
	return true;
}

static void atomic_dec(atomic_t *value) { assert(*value > 0); --*value; }
static int atomic_inc_return(atomic_t *value) { return ++*value; }
static int atomic_dec_return(atomic_t *value) { assert(*value > 0); return --*value; }
static int atomic_read(atomic_t *value) { return *value; }
static void mutex_lock(struct mutex *lock) { assert(!lock->held); lock->held = true; }
static void mutex_unlock(struct mutex *lock) { assert(lock->held); lock->held = false; }
static struct mutex *take_lock(struct mutex *lock) { mutex_lock(lock); return lock; }
static void drop_lock(struct mutex **lock) { mutex_unlock(*lock); }
#define guard(kind) struct mutex *held __attribute__((cleanup(drop_lock))) = take_lock
static void mutex_destroy(struct mutex *lock) { assert(!lock->held); }
#define lockdep_assert_held(lock) assert((lock)->held)
#define WARN_ON(value) (value)
static void refcount_inc(int *value) { ++*value; }
static void refcount_dec(int *value) { assert(*value > 1); --*value; }
static void msm_gem_vma_get(struct drm_gem_object *obj) { ++obj->vmas; }
static void msm_gem_vma_put(struct drm_gem_object *obj)
{
	assert(obj->vmas);
	if (!--obj->vmas)
		obj->mapped = false;
}

static int msm_gem_get_and_pin_iova(struct drm_gem_object *obj,
				  struct drm_gpuvm *vm, uint64_t *iova)
{
	assert(vm && obj->vmas);
	if (refuse_pin == obj)
		return -12;
	if (!obj->mapped)
		++obj->maps;
	obj->mapped = true;
	++obj->pins;
	*iova = 1;
	return 0;
}

static void msm_gem_unpin_iova(struct drm_gem_object *obj, struct drm_gpuvm *vm)
{
	assert(vm && obj->pins);
	--obj->pins;
}

static void drm_gem_fb_destroy(struct drm_framebuffer *fb)
{
	assert(!fb->obj[0]->pins);
	/* The object can also belong to another framebuffer. */
	++destroyed;
}

#include "msm-fb-actual.inc"

struct drm_writeback_job { int unused; };
struct dpu_encoder_phys;
struct dpu_encoder_phys_ops {
	int (*prepare_wb_job)(struct dpu_encoder_phys *, struct drm_writeback_job *);
	void (*cleanup_wb_job)(struct dpu_encoder_phys *, struct drm_writeback_job *);
};
struct dpu_encoder_phys {
	struct dpu_encoder_phys_ops ops;
	int result;
	bool prepared;
};
struct dpu_encoder_virt {
	int num_phys_encs;
	struct dpu_encoder_phys *phys_encs[2];
};
struct drm_encoder { struct dpu_encoder_virt *dpu; };

static struct dpu_encoder_virt *to_dpu_encoder_virt(struct drm_encoder *enc)
{
	return enc->dpu;
}

static int prepare_wb(struct dpu_encoder_phys *phys, struct drm_writeback_job *job)
{
	assert(job && !phys->prepared);
	if (phys->result)
		return phys->result;
	phys->prepared = true;
	return 0;
}

static void cleanup_wb(struct dpu_encoder_phys *phys, struct drm_writeback_job *job)
{
	assert(job && phys->prepared);
	phys->prepared = false;
}

#include "dpu-wb-actual.inc"

static void check_writeback(void)
{
	const struct dpu_encoder_phys_ops ops = { prepare_wb, cleanup_wb };
	struct dpu_encoder_phys first = { .ops = ops };
	struct dpu_encoder_phys second = { .ops = ops, .result = -12 };
	struct dpu_encoder_virt dpu = {
		.num_phys_encs = 2, .phys_encs = { &first, &second },
	};
	struct drm_encoder enc = { .dpu = &dpu };
	struct drm_writeback_job job = {};

	assert(dpu_encoder_prepare_wb_job(&enc, &job) == -12);
	assert(!first.prepared && !second.prepared);
	second.result = 0;
	assert(!dpu_encoder_prepare_wb_job(&enc, &job));
	assert(first.prepared && second.prepared);
	dpu_encoder_cleanup_wb_job(&enc, &job);
	assert(!first.prepared && !second.prepared);
}

int main(void)
{
	const struct drm_format_info rgb = { .num_planes = 1, .cpp = {4} };
	struct drm_gpuvm vm = {};
	struct msm_kms kms = { .vm = &vm };
	struct msm_drm_private priv = { .kms = &kms };
	struct drm_device dev = { .dev_private = &priv };
	struct drm_gem_object obj[5] = {};
	struct msm_framebuffer frame[5] = {};

	for (unsigned int i = 0; i < 5; i++) {
		obj[i].size = NATIVE_BYTES;
		frame[i].base = (struct drm_framebuffer) {
			.dev = &dev, .format = &rgb, .obj = { &obj[i] },
			.width = 3200, .height = 2136,
		};
		frame[i].dirtyfb = 1;
	}

	assert(!uke_o82_scanout_vma);
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, false));
	msm_framebuffer_cleanup(&frame[0].base, false);
	assert(!obj[0].vmas && !obj[0].mapped && !uke_scanout_vmas);

	uke_o82_scanout_vma = true;
	assert(!msm_framebuffer_prepare(&frame[4].base, false));
	msm_framebuffer_cleanup(&frame[4].base, false);
	assert(!frame[4].uke_vma_retained && !obj[4].vmas);
	uke_machine = false;
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, false));
	msm_framebuffer_cleanup(&frame[0].base, false);
	assert(!uke_scanout_vmas && !obj[0].vmas);
	uke_machine = true;
	frame[0].base.width = 2400;
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, false));
	msm_framebuffer_cleanup(&frame[0].base, false);
	assert(!uke_scanout_vmas && !obj[0].vmas);
	frame[0].base.width = 3200;
	obj[0].size = NATIVE_BYTES + 4096;
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, false));
	msm_framebuffer_cleanup(&frame[0].base, false);
	assert(!uke_scanout_vmas && !obj[0].vmas);
	obj[0].size = NATIVE_BYTES;

	for (unsigned int i = 0; i < 5; i++) {
		assert(!msm_framebuffer_prepare_scanout(&frame[i].base, true));
		assert(obj[i].pins == 1);
		msm_framebuffer_cleanup(&frame[i].base, true);
		assert(!obj[i].pins && frame[i].dirtyfb == 1);
	}
	assert(uke_scanout_vmas == 4 && !obj[4].vmas);

	uke_o82_scanout_vma = false;
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, true));
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, true));
	assert(obj[0].pins == 1 && obj[0].vmas == 2);
	msm_framebuffer_cleanup(&frame[0].base, true);
	assert(obj[0].pins == 1);
	msm_framebuffer_cleanup(&frame[0].base, true);
	assert(!obj[0].pins && obj[0].vmas == 1 && frame[0].dirtyfb == 1);
	assert(!msm_framebuffer_prepare_scanout(&frame[0].base, false));
	msm_framebuffer_cleanup(&frame[0].base, false);
	assert(obj[0].maps == 5 && obj[0].vmas == 1 && !obj[0].pins);
	msm_framebuffer_destroy(&frame[0].base);
	assert(uke_scanout_vmas == 3);
	assert(!msm_framebuffer_prepare_scanout(&frame[4].base, false));
	msm_framebuffer_cleanup(&frame[4].base, false);
	assert(!frame[4].uke_vma_retained);

	uke_o82_scanout_vma = true;
	assert(!msm_framebuffer_prepare(&frame[4].base, false));
	msm_framebuffer_cleanup(&frame[4].base, false);
	assert(!frame[4].uke_vma_retained && !obj[4].vmas);
	assert(!msm_framebuffer_prepare_scanout(&frame[4].base, false));
	msm_framebuffer_cleanup(&frame[4].base, false);
	assert(uke_scanout_vmas == 4 && frame[4].uke_vma_retained);
	for (unsigned int i = 1; i < 5; i++)
		msm_framebuffer_destroy(&frame[i].base);
	assert(!uke_scanout_vmas && destroyed == 5);

	const struct drm_format_info planar = { .num_planes = 2, .cpp = {4, 1} };
	struct msm_framebuffer retry = {
		.base = {
			.dev = &dev, .format = &planar,
			.obj = { &obj[0], &obj[1] },
			.width = 3200, .height = 2136,
		},
		.dirtyfb = 1,
	};

	refuse_pin = &obj[1];
	assert(msm_framebuffer_prepare_scanout(&retry.base, true) == -12);
	assert(!retry.prepare_count && retry.dirtyfb == 1);
	assert(!retry.iova[0] && !retry.iova[1]);
	assert(!obj[0].pins && !obj[0].vmas && !obj[1].vmas);
	assert(!retry.uke_vma_retained && !uke_scanout_vmas);

	refuse_pin = NULL;
	assert(!msm_framebuffer_prepare_scanout(&retry.base, true));
	assert(retry.prepare_count == 1 && retry.dirtyfb == 2);
	assert(obj[0].pins == 1 && obj[1].pins == 1);
	msm_framebuffer_cleanup(&retry.base, true);
	assert(!retry.prepare_count && retry.dirtyfb == 1);
	assert(!obj[0].pins && !obj[0].vmas && !obj[1].pins && !obj[1].vmas);
	assert(!retry.uke_vma_retained && !uke_scanout_vmas);
	msm_framebuffer_cleanup(&retry.base, false);
	assert(!retry.prepare_count && retry.dirtyfb == 1);
	msm_framebuffer_destroy(&retry.base);

	struct msm_framebuffer shared_a = { .base = { .dev = &dev, .format = &rgb, .obj = { &obj[0] }, .width = 3200, .height = 2136 }, .dirtyfb = 1 };
	struct msm_framebuffer shared_b = shared_a;
	assert(!msm_framebuffer_prepare(&shared_a.base, false));
	assert(!msm_framebuffer_prepare_scanout(&shared_a.base, true));
	assert(shared_a.uke_vma_retained && obj[0].pins == 1 && obj[0].vmas == 2);
	msm_framebuffer_cleanup(&shared_a.base, false);
	msm_framebuffer_cleanup(&shared_a.base, true);
	assert(!msm_framebuffer_prepare_scanout(&shared_b.base, false));
	msm_framebuffer_cleanup(&shared_b.base, false);
	assert(obj[0].vmas == 2 && uke_scanout_vmas == 2);
	msm_framebuffer_destroy(&shared_a.base);
	assert(obj[0].mapped && obj[0].vmas == 1 && uke_scanout_vmas == 1);
	msm_framebuffer_destroy(&shared_b.base);
	assert(!obj[0].mapped && !obj[0].vmas && !uke_scanout_vmas);
	check_writeback();
	puts("Native scanout VMA ownership, limits, release, and retry passed.");
	return 0;
}
