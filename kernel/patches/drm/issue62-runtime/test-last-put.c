#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
struct drm_gpuvm { int dummy; };
struct msm_kms { struct drm_gpuvm *vm; };
struct msm_drm_private { struct msm_kms *kms; };
struct drm_device { struct msm_drm_private *dev_private; };
struct drm_gem_object { struct drm_device *dev; int vma_ref; bool mapped; };
struct drm_exec { bool locked; };
#define CONFIG_DRM_MSM_KMS 1
#define to_msm_bo(o) (o)
static bool acquire_while_waiting;
static unsigned int unmapped;
static int atomic_dec_return(int *v) { assert(*v > 0); return --*v; }
static int atomic_read(int *v) { return *v; }
static void atomic_inc(int *v) { ++*v; }
static void msm_gem_lock_vm_and_obj(struct drm_exec *e, struct drm_gem_object *o, struct drm_gpuvm *vm)
{
    assert(vm);
    /* A new owner gets the object and maps it before the old put locks it. */
    if (acquire_while_waiting) {
        atomic_inc(&o->vma_ref);
        o->mapped = true;
        acquire_while_waiting = false;
    }
    e->locked = true;
}
static void put_iova_spaces(struct drm_gem_object *o, struct drm_gpuvm *vm, bool close, const char *reason)
{
    assert(vm && close && reason);
    o->mapped = false;
    unmapped++;
}
static void drm_exec_fini(struct drm_exec *e) { assert(e->locked); e->locked = false; }
#include "vma-put.inc"
int main(void)
{
    struct drm_gpuvm vm = {0};
    struct msm_kms kms = {&vm};
    struct msm_drm_private priv = {&kms};
    struct drm_device dev = {&priv};
    struct drm_gem_object obj = {&dev, 1, true};
    acquire_while_waiting = true;
    msm_gem_vma_put(&obj);
    if (obj.vma_ref != 1 || !obj.mapped || unmapped) {
        puts("Stale last put unmapped a newly acquired KMS reference.");
        return 1;
    }
    msm_gem_vma_put(&obj);
    assert(obj.vma_ref == 0 && !obj.mapped && unmapped == 1);
    msm_gem_vma_get(&obj);
    msm_gem_vma_get(&obj);
    obj.mapped = true;
    msm_gem_vma_put(&obj);
    assert(obj.vma_ref == 1 && obj.mapped && unmapped == 1);
    msm_gem_vma_put(&obj);
    assert(obj.vma_ref == 0 && !obj.mapped && unmapped == 2);
    puts("KMS last-put recheck preserves a concurrent new mapping and releases it once.");
}
