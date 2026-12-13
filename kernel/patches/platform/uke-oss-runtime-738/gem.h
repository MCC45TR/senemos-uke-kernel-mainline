// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#define PAGE_SHIFT 12
#define MSM_BO_WC 2
#define DMA_BIDIRECTIONAL 0
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define ERR_CAST(p) ((void *)(p))
#define PTR_ERR(p) ((intptr_t)(p))
#define ERR_PTR(n) ((void *)(intptr_t)(n))
#define DRM_DEV_ERROR(...) ((void)0)
#define kref_read(p) 0
#define drm_gpuvm_bo_gem_evict(...) abort()
#define msm_gem_assert_locked(o) assert((o) == &bo.base)
#define to_msm_bo(o) ((struct msm_gem_object *)(o))
struct device { int n; };
struct sg_table { int n; };
struct page { int n; };
struct drm_device { struct device *dev; long dev_private; };
struct drm_gem_object { struct drm_device *dev; size_t size; };
static struct msm_gem_object {
	struct drm_gem_object base;
	struct sg_table *sgt;
	struct page **pages;
	unsigned flags;
} bo;
static struct page *pages[1];
static struct device parent;
static struct drm_device drm = { &parent, 5 };
static int failure, refs, tables, maps, gets, dirty_puts, moves, sg_free;
static ssize_t balance;
static struct page **drm_gem_get_pages(struct drm_gem_object *o)
{
	assert(!refs && o == &bo.base);
	gets++;
	if (failure == 1)
		return ERR_PTR(-ENOMEM);
	refs++;
	return pages;
}
static struct sg_table *drm_prime_pages_to_sg(struct drm_device *d, struct page **p, size_t n)
{
	assert(d == &drm && p == pages && n == bo.base.size >> PAGE_SHIFT);
	if (failure == 2)
		return ERR_PTR(-ENOMEM);
	tables++;
	return malloc(sizeof(struct sg_table));
}
static int dma_map_sgtable(struct device *d, struct sg_table *s, int dir, int a)
{
	assert(d == &parent && s && !maps && !dir && !a);
	if (failure == 3)
		return -EIO;
	maps++;
	return 0;
}
static void dma_unmap_sgtable(struct device *d, struct sg_table *s, int dir, int a)
{
	assert(d == &parent && s == bo.sgt && maps == 1 && !dir && !a);
	maps--;
}
static void sg_free_table(struct sg_table *s)
{
	assert(!maps && tables == 1 && s);
	tables--;
	sg_free++;
}
#define kfree(s) free(s)
static void drm_gem_put_pages(struct drm_gem_object *o, struct page **p, bool dirty, bool a)
{
	assert(o == &bo.base && p == pages && !a && refs == 1 && !maps && !tables);
	refs--;
	dirty_puts += dirty;
}
static void update_device_mem(long v, ssize_t value)
{
	assert(v == 5);
	balance += value;
}
static void update_lru(struct drm_gem_object *o)
{
	assert(o == &bo.base && !!bo.pages == !!bo.sgt);
	moves++;
}
