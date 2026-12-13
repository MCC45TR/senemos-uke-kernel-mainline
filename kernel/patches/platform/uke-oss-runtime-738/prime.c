// SPDX-License-Identifier: GPL-2.0-only
/* Run MSM PRIME and the KMS owner functions with a fallible dma-buf exporter. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MSM_BO_NO_SHARE 1
#define KBUILD_MODNAME "msm"
#define CONFIG_DRM_MSM_KMS 1
#define ERR_PTR(err) ((void *)(intptr_t)(err))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define to_msm_bo(obj) (obj)
#define atomic_inc(p) (++*(p))
#define atomic_dec_return(p) (--*(p))
#define atomic_read(p) (*(p))

struct kms { int vm; };
struct msm_drm_private { struct kms *kms; };
struct fops { int owner; };
struct driver { struct fops *fops; };
struct drm_device { struct driver *driver; struct msm_drm_private *dev_private; };
struct drm_gem_object {
	struct drm_device *dev;
	int size, flags, resv, vma_ref, refs;
};
struct dma_buf { struct drm_gem_object *priv; const void *ops; };
struct dma_buf_export_info {
	const char *exp_name;
	const void *ops;
	int owner, flags, size, resv;
	struct drm_gem_object *priv;
};
struct drm_exec { bool locked; };

static const int msm_gem_prime_dmabuf_ops;
static struct dma_buf shared;
static int fail, attempts, releases, foreign, unmaps, locks;
static bool reacquire;

static void msm_gem_lock_vm_and_obj(struct drm_exec *e, struct drm_gem_object *obj, int vm)
{
	assert(vm == 7 && !obj->vma_ref);
	e->locked = true;
	locks++;
	if (reacquire) {
		reacquire = false;
		obj->vma_ref++;
	}
}

static void drm_exec_fini(struct drm_exec *e)
{
	assert(e->locked);
	e->locked = false;
}

static void put_iova_spaces(struct drm_gem_object *obj, int vm, bool close, const char *why)
{
	assert(!obj->vma_ref && vm == 7 && close && !strcmp(why, "vma_put"));
	unmaps++;
}

static void drm_gem_object_get(struct drm_gem_object *obj)
{
	assert(obj->refs > 0);
	obj->refs++;
}

static struct drm_gem_object *drm_gem_prime_import(struct drm_device *dev, struct dma_buf *buf)
{
	assert(dev != buf->priv->dev || buf->ops != &msm_gem_prime_dmabuf_ops);
	foreign++;
	return ERR_PTR(-EXDEV);
}

static struct dma_buf *drm_gem_dmabuf_export(struct drm_device *dev, struct dma_buf_export_info *info)
{
	assert(dev == info->priv->dev && info->ops == &msm_gem_prime_dmabuf_ops);
	assert(info->owner == 23 && info->flags == 9 && !strcmp(info->exp_name, "msm"));
	assert(info->size == info->priv->size && info->resv == info->priv->resv);
	attempts++;
	if (fail)
		return ERR_PTR(fail);
	drm_gem_object_get(info->priv);
	shared = (struct dma_buf){ info->priv, info->ops };
	return &shared;
}

static void drm_gem_dmabuf_release(struct dma_buf *buf)
{
	assert(buf->priv->refs > 0);
	buf->priv->refs--;
	releases++;
}

#include "prime-under-test.h"

static void exercise(int owners, int error, int tries, int mode, bool close_first)
{
	struct kms kms = { 7 };
	struct msm_drm_private priv = { mode ? &kms : NULL };
	struct fops fops = { 23 };
	struct driver driver = { &fops };
	struct drm_device dev = { &driver, &priv }, peer = { &driver, &priv };
	struct drm_gem_object obj = { &dev, 4096, MSM_BO_NO_SHARE, 11, owners, 1 };
	struct dma_buf *buf;

	attempts = releases = foreign = locks = unmaps = 0;
	reacquire = mode == 2;
	assert(msm_gem_prime_export(&obj, 9) == ERR_PTR(-EPERM));
	assert(!attempts && obj.vma_ref == owners && obj.refs == 1);
	obj.flags = 0;
	fail = error;
	for (int n = 1; n <= tries; n++) {
		buf = msm_gem_prime_export(&obj, 9);
		assert(buf == ERR_PTR(error) && attempts == n);
		if (obj.vma_ref != owners)
			fprintf(stderr, "export error=%d refs=%d expected=%d\n",
				error, obj.vma_ref, owners);
		assert(obj.vma_ref == owners && obj.refs == 1);
		assert(!locks && !unmaps && !releases);
	}

	fail = 0;
	buf = msm_gem_prime_export(&obj, 9);
	assert(buf == &shared && obj.vma_ref == owners + 1 && obj.refs == 2);
	assert(msm_gem_prime_import(&dev, buf) == &obj);
	assert(obj.refs == 3 && !foreign && obj.vma_ref == owners + 1);
	obj.refs--;
	assert(msm_gem_prime_import(&peer, buf) == ERR_PTR(-EXDEV));
	assert(foreign == 1 && obj.refs == 2 && obj.vma_ref == owners + 1);
	if (close_first)
		while (owners-- > 0)
			msm_gem_vma_put(&obj);
	assert(!locks && !unmaps && !releases);
	msm_gem_dmabuf_release(buf);
	assert(obj.refs == 1 && releases == 1);
	if (!close_first)
		while (owners-- > 0)
			msm_gem_vma_put(&obj);
	if (mode == 2) {
		assert(obj.vma_ref == 1 && !unmaps && locks == 1);
		msm_gem_vma_put(&obj);
	}
	assert(!obj.vma_ref && unmaps == !!mode && locks == mode);
}

int main(void)
{
	int errors[] = { -ENOMEM, -ENOENT, -EINVAL, -ENFILE };

	for (int n = 1; n <= 8; n++)
		for (int j = 0; j < 4; j++)
			for (int tries = 0; tries <= 8; tries++)
				for (int mode = 0; mode <= 2; mode++)
					for (int first = 0; first <= 1; first++)
						exercise(n, errors[j], tries, mode, first);
	puts("PASS MSM PRIME failed exports, retry, self-import and final KMS release in 1728 cases");
	return 0;
}
