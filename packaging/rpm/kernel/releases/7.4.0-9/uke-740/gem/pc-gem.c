// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>

struct drm_gem_object { void *dma_buf; };
struct msm_gem_object {
	struct drm_gem_object base;
	void *sgt;
	unsigned madv;
};
struct vm_area_struct {
	void *vm_ops, *vm_private_data;
	unsigned flags, vm_page_prot;
};
static struct msm_gem_object bo;
static int calls, puts_count, result, gets;
static struct page **get_pages(struct drm_gem_object *obj)
{
	assert(obj == &bo.base && !obj->dma_buf && !bo.sgt);
	gets++;
	if (!result)
		bo.sgt = &bo;
	return (struct page **)(intptr_t)result;
}

static int dma_buf_mmap(void *buf, struct vm_area_struct *vma, int offset)
{
	assert(buf == &bo && !offset && !vma->vm_ops && !vma->vm_private_data);
	calls++;
	if (!result)
		vma->vm_private_data = buf;
	return result;
}

#define drm_gem_object_put(obj) do { assert((obj) == &bo.base); puts_count++; } while (0)
#define msm_gem_assert_locked(obj) assert((obj) == &bo.base)
#define drm_gem_is_imported(obj) (!!(obj)->dma_buf)
#define to_msm_bo(obj) ((struct msm_gem_object *)(obj))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((intptr_t)(p))
#define DRM_DEV_DEBUG_DRIVER(...) ((void)0)
#define VM_PFNMAP 1
#define VM_DONTEXPAND 2
#define VM_DONTDUMP 4
#define vm_flags_set(v, f) ((v)->flags |= (f))
#define vma_get_page_prot(v) ((v)->vm_page_prot)
#define msm_gem_pgprot(b, p) (assert((b) == &bo), (p) + 1)
#include "gem.inc"

int main(void)
{
	struct drm_gem_object *obj = &bo.base;
	struct vm_area_struct vma = { .vm_ops = obj, .vm_private_data = obj };

	result = -ENOMEM;
	assert(msm_gem_make_resident_locked(obj, 0) == -ENOMEM && !bo.sgt);
	result = 0;
	assert(!msm_gem_make_resident_locked(obj, 0) && bo.sgt);
	assert(!msm_gem_make_resident_locked(obj, 0) && gets == 2);
	assert(!msm_gem_object_mmap(obj, &vma) && vma.flags == 7);
	assert(vma.vm_page_prot == 1 && !calls && !puts_count);
	obj->dma_buf = &bo;
	bo.madv = 1;
	assert(msm_gem_make_resident_locked(obj, 0) == -EBUSY);
	assert(!msm_gem_make_resident_locked(obj, 1) && gets == 2);
	result = -EACCES;
	assert(msm_gem_object_mmap(obj, &vma) == -EACCES);
	assert(calls == 1 && !puts_count && !vma.vm_private_data);
	result = 0;
	vma.vm_ops = obj;
	assert(!msm_gem_object_mmap(obj, &vma));
	assert(calls == 2 && puts_count == 1 && vma.vm_private_data == &bo);
	puts("PASS GEM native retry, SG residency, madv and delegated mmap references");
}
