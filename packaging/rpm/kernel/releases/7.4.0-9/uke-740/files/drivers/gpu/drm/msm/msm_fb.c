// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2013 Red Hat
 * Author: Rob Clark <robdclark@gmail.com>
 */

#include <drm/drm_crtc.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_probe_helper.h>
#include <linux/dma-buf.h>
#include <linux/list.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/sizes.h>

#include "disp/mdp_format.h"
#include "msm_drv.h"
#include "msm_kms.h"
#include "msm_gem.h"

struct msm_framebuffer {
	struct drm_framebuffer base;
	const struct msm_format *format;

	/* Count of # of attached planes which need dirtyfb: */
	refcount_t dirtyfb;
	/* Serialises prepare/cleanup, including the cached plane addresses. */
	struct mutex pin_lock;

	/* Framebuffer per-plane address, if pinned, else zero: */
	uint64_t iova[DRM_FORMAT_MAX_PLANES];
	atomic_t prepare_count;
	bool uke_vma_retained;
	struct list_head uke_video_pin_entry;
	size_t uke_video_pin_bytes;
};
#define to_msm_framebuffer(x) container_of(x, struct msm_framebuffer, base)

static int msm_framebuffer_dirtyfb(struct drm_framebuffer *fb,
				   struct drm_file *file_priv, unsigned int flags,
				   unsigned int color, struct drm_clip_rect *clips,
				   unsigned int num_clips)
{
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);

	/* If this fb is not used on any display requiring pixel data to be
	 * flushed, then skip dirtyfb
	 */
	if (refcount_read(&msm_fb->dirtyfb) == 1)
		return 0;

	return drm_atomic_helper_dirtyfb(fb, file_priv, flags, color,
					 clips, num_clips);
}

#define UKE_SCANOUT_VMA_LIMIT 4
static atomic_t uke_scanout_vmas = ATOMIC_INIT(0);
static bool uke_o82_scanout_vma = true;
module_param(uke_o82_scanout_vma, bool, 0644);
MODULE_PARM_DESC(uke_o82_scanout_vma,
		 "Retain up to four native Uke scanout VMAs until framebuffer destruction");

/* Four observed 4K and four internal NV12 buffers fit within this budget. */
#define UKE_VIDEO_PIN_BUDGET SZ_64M
static DEFINE_MUTEX(uke_video_pins_lock);
static size_t uke_video_pin_bytes;
static bool uke_o82_video_scanout_pins;
module_param(uke_o82_video_scanout_pins, bool, 0444);
MODULE_PARM_DESC(uke_o82_video_scanout_pins,
		 "Keep bounded imported Uke NV12 scanout pins for framebuffer reuse");

static void msm_framebuffer_unpin_planes(struct drm_framebuffer *fb, int n);

/* Called with pin_lock held, after every plane has a successful active pin. */
static void msm_framebuffer_retain_uke_vma(struct msm_framebuffer *msm_fb)
{
	struct drm_framebuffer *fb = &msm_fb->base;

	lockdep_assert_held(&msm_fb->pin_lock);
	if (msm_fb->uke_vma_retained || !READ_ONCE(uke_o82_scanout_vma) ||
	    fb->format->num_planes != 1 || fb->format->cpp[0] != 4 ||
	    fb->width != 3200 || fb->height != 2136 ||
	    fb->obj[0]->size != 3200 * 2136 * 4 ||
	    !of_machine_is_compatible("xiaomi,uke"))
		return;

	if (!atomic_add_unless(&uke_scanout_vmas, 1, UKE_SCANOUT_VMA_LIMIT))
		return;

	/*
	 * The framebuffer already owns the GEM object. Retain only an extra
	 * VMA reference; the active scanout pin is still dropped at cleanup.
	 */
	msm_gem_vma_get(fb->obj[0]);
	msm_fb->uke_vma_retained = true;
}

static void msm_framebuffer_retain_uke_video_pins(struct msm_framebuffer *msm_fb)
{
	struct drm_framebuffer *fb = &msm_fb->base;
	struct msm_drm_private *priv = fb->dev->dev_private;
	struct msm_kms *kms = priv->kms;
	size_t bytes;
	int i;

	lockdep_assert_held(&msm_fb->pin_lock);
	if (!uke_o82_video_scanout_pins || msm_fb->uke_video_pin_bytes ||
	    fb->format->format != DRM_FORMAT_NV12 || fb->format->num_planes != 2 ||
	    fb->modifier != DRM_FORMAT_MOD_QCOM_COMPRESSED ||
	    !of_machine_is_compatible("xiaomi,uke"))
		return;

	for (i = 0; i < fb->format->num_planes; i++) {
		struct dma_buf_attachment *attach = fb->obj[i]->import_attach;

		if (!attach || attach->importer_ops || dma_buf_is_dynamic(attach->dmabuf))
			return;
	}

	bytes = fb->obj[0]->size;
	if (bytes > UKE_VIDEO_PIN_BUDGET)
		return;
	if (fb->obj[1] != fb->obj[0]) {
		if (fb->obj[1]->size > UKE_VIDEO_PIN_BUDGET - bytes)
			return;
		bytes += fb->obj[1]->size;
	}
	if (!bytes)
		return;

	guard(mutex)(&uke_video_pins_lock);
	if (kms->uke_video_pins_draining ||
	    bytes > UKE_VIDEO_PIN_BUDGET - uke_video_pin_bytes)
		return;

	/* Keep the completed pins with the framebuffer that owns the objects. */
	list_add_tail(&msm_fb->uke_video_pin_entry, &kms->uke_video_pin_fbs);
	uke_video_pin_bytes += bytes;
	msm_fb->uke_video_pin_bytes = bytes;
}

/* Hold the framebuffer's pin lock, or own its final reference release. */
static void msm_framebuffer_release_uke_video_pins(struct msm_framebuffer *msm_fb)
{
	struct drm_framebuffer *fb = &msm_fb->base;

	lockdep_assert_held(&uke_video_pins_lock);
	if (!msm_fb->uke_video_pin_bytes)
		return;

	/* An active prepare stays paired with ordinary plane cleanup. */
	if (!atomic_read(&msm_fb->prepare_count)) {
		memset(msm_fb->iova, 0, sizeof(msm_fb->iova));
		msm_framebuffer_unpin_planes(fb, fb->format->num_planes);
	}
	uke_video_pin_bytes -= msm_fb->uke_video_pin_bytes;
	msm_fb->uke_video_pin_bytes = 0;
	list_del(&msm_fb->uke_video_pin_entry);
}

void msm_framebuffer_drain_uke_video_pins(struct msm_kms *kms)
{
	struct msm_framebuffer *msm_fb;

	if (!uke_o82_video_scanout_pins)
		return;

	mutex_lock(&uke_video_pins_lock);
	kms->uke_video_pins_draining = true;
	while (!list_empty(&kms->uke_video_pin_fbs)) {
		msm_fb = list_first_entry(&kms->uke_video_pin_fbs,
					  struct msm_framebuffer, uke_video_pin_entry);
		if (!kref_get_unless_zero(&msm_fb->base.base.refcount)) {
			/* The final destructor is serialised by this same lock. */
			msm_framebuffer_release_uke_video_pins(msm_fb);
			continue;
		}
		mutex_unlock(&uke_video_pins_lock);

		mutex_lock(&msm_fb->pin_lock);
		mutex_lock(&uke_video_pins_lock);
		msm_framebuffer_release_uke_video_pins(msm_fb);
		mutex_unlock(&uke_video_pins_lock);
		mutex_unlock(&msm_fb->pin_lock);
		drm_framebuffer_put(&msm_fb->base);

		mutex_lock(&uke_video_pins_lock);
	}
	mutex_unlock(&uke_video_pins_lock);
}

static void msm_framebuffer_destroy(struct drm_framebuffer *fb)
{
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);

	if (uke_o82_video_scanout_pins) {
		guard(mutex)(&uke_video_pins_lock);
		msm_framebuffer_release_uke_video_pins(msm_fb);
	}

	if (msm_fb->uke_vma_retained) {
		msm_gem_vma_put(fb->obj[0]);
		atomic_dec(&uke_scanout_vmas);
	}

	mutex_destroy(&msm_fb->pin_lock);
	drm_gem_fb_destroy(fb);
}

static const struct drm_framebuffer_funcs msm_framebuffer_funcs = {
	.create_handle = drm_gem_fb_create_handle,
	.destroy = msm_framebuffer_destroy,
	.dirty = msm_framebuffer_dirtyfb,
};

#ifdef CONFIG_DEBUG_FS
void msm_framebuffer_describe(struct drm_framebuffer *fb, struct seq_file *m)
{
	struct msm_gem_stats stats = {};
	int i, n = fb->format->num_planes;

	seq_printf(m, "fb: %dx%d@%4.4s (%2d, ID:%d)\n",
			fb->width, fb->height, (char *)&fb->format->format,
			drm_framebuffer_read_refcount(fb), fb->base.id);

	for (i = 0; i < n; i++) {
		seq_printf(m, "   %d: offset=%d pitch=%d, obj: ",
				i, fb->offsets[i], fb->pitches[i]);
		msm_gem_describe(fb->obj[i], m, &stats);
	}
}
#endif

static void msm_framebuffer_unpin_planes(struct drm_framebuffer *fb, int n)
{
	struct msm_drm_private *priv = fb->dev->dev_private;
	struct drm_gpuvm *vm = priv->kms->vm;
	int i;

	for (i = 0; i < n; i++) {
		msm_gem_unpin_iova(fb->obj[i], vm);
		msm_gem_vma_put(fb->obj[i]);
	}
}

/* prepare/pin all the fb's bo's for scanout.
 */
static int msm_framebuffer_pin(struct drm_framebuffer *fb, bool needs_dirtyfb,
			       bool scanout)
{
	struct msm_drm_private *priv = fb->dev->dev_private;
	struct drm_gpuvm *vm = priv->kms->vm;
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);
	int ret, i, n = fb->format->num_planes;

	guard(mutex)(&msm_fb->pin_lock);

	if (needs_dirtyfb)
		refcount_inc(&msm_fb->dirtyfb);

	if (atomic_inc_return(&msm_fb->prepare_count) > 1 ||
	    msm_fb->uke_video_pin_bytes)
		goto prepared;

	for (i = 0; i < n; i++) {
		msm_gem_vma_get(fb->obj[i]);
		ret = msm_gem_get_and_pin_iova(fb->obj[i], vm, &msm_fb->iova[i]);
		drm_dbg_state(fb->dev, "FB[%u]: iova[%d]: %08llx (%d)\n",
			      fb->base.id, i, msm_fb->iova[i], ret);
		if (ret) {
			msm_gem_vma_put(fb->obj[i]);
			msm_framebuffer_unpin_planes(fb, i);
			memset(msm_fb->iova, 0, sizeof(msm_fb->iova));
			atomic_dec(&msm_fb->prepare_count);
			if (needs_dirtyfb)
				refcount_dec(&msm_fb->dirtyfb);
			return ret;
		}
	}

prepared:
	if (scanout) {
		msm_framebuffer_retain_uke_vma(msm_fb);
		msm_framebuffer_retain_uke_video_pins(msm_fb);
	}
	return 0;
}

int msm_framebuffer_prepare(struct drm_framebuffer *fb, bool needs_dirtyfb)
{
	return msm_framebuffer_pin(fb, needs_dirtyfb, false);
}

int msm_framebuffer_prepare_scanout(struct drm_framebuffer *fb,
				   bool needs_dirtyfb)
{
	return msm_framebuffer_pin(fb, needs_dirtyfb, true);
}

void msm_framebuffer_cleanup(struct drm_framebuffer *fb, bool needed_dirtyfb)
{
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);

	guard(mutex)(&msm_fb->pin_lock);

	if (WARN_ON(!atomic_read(&msm_fb->prepare_count)))
		return;

	if (needed_dirtyfb)
		refcount_dec(&msm_fb->dirtyfb);

	if (atomic_dec_return(&msm_fb->prepare_count) || msm_fb->uke_video_pin_bytes)
		return;

	memset(msm_fb->iova, 0, sizeof(msm_fb->iova));

	msm_framebuffer_unpin_planes(fb, fb->format->num_planes);
}

uint32_t msm_framebuffer_iova(struct drm_framebuffer *fb, int plane)
{
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);
	return msm_fb->iova[plane] + fb->offsets[plane];
}

struct drm_gem_object *msm_framebuffer_bo(struct drm_framebuffer *fb, int plane)
{
	return drm_gem_fb_get_obj(fb, plane);
}

const struct msm_format *msm_framebuffer_format(struct drm_framebuffer *fb)
{
	struct msm_framebuffer *msm_fb = to_msm_framebuffer(fb);
	return msm_fb->format;
}

static struct drm_framebuffer *
msm_framebuffer_init(struct drm_device *dev, const struct drm_format_info *info,
		     const struct drm_mode_fb_cmd2 *mode_cmd,
		     struct drm_gem_object **bos)
{
	struct msm_drm_private *priv = dev->dev_private;
	struct msm_kms *kms = priv->kms;
	struct msm_framebuffer *msm_fb = NULL;
	struct drm_framebuffer *fb;
	const struct msm_format *format;
	u32 ubwc_pitch[4], ubwc_size[4];
	int ret, i, n;

	drm_dbg_state(dev, "create framebuffer: mode_cmd=%p (%dx%d@%p4cc)\n",
		      mode_cmd, mode_cmd->width, mode_cmd->height,
		      &mode_cmd->pixel_format);

	n = info->num_planes;
	format = mdp_get_format(kms, mode_cmd->pixel_format,
			mode_cmd->modifier[0]);
	if (!format) {
		DRM_DEV_ERROR(dev->dev, "unsupported pixel format: %p4cc\n",
			      &mode_cmd->pixel_format);
		ret = -EINVAL;
		goto fail;
	}

	msm_fb = kzalloc_obj(*msm_fb);
	if (!msm_fb) {
		ret = -ENOMEM;
		goto fail;
	}

	fb = &msm_fb->base;

	msm_fb->format = format;

	if (n > ARRAY_SIZE(fb->obj)) {
		ret = -EINVAL;
		goto fail;
	}

	if (format->fetch_mode == MDP_FETCH_UBWC)
		mdp_format_ubwc_plane_sizes(format, mode_cmd->width,
					    mode_cmd->height, ubwc_pitch,
					    ubwc_size);

	for (i = 0; i < n; i++) {
		unsigned int width = mode_cmd->width / (i ? info->hsub : 1);
		unsigned int height = mode_cmd->height / (i ? info->vsub : 1);
		u64 min_size;

		if (format->fetch_mode == MDP_FETCH_UBWC) {
			/*
			 * The CbCr planes follow the Y data in the first buffer,
			 * offsets[1] and pitches[1] are not used.
			 */
			if (i > 0) {
				if (bos[i] != bos[0]) {
					ret = UERR(EINVAL, dev,
						   "plane %d not in the first buffer", i);
					goto fail;
				}
				min_size = 0;
			} else if (mode_cmd->pitches[0] != ubwc_pitch[0]) {
				ret = UERR(EINVAL, dev, "pitch %u, expected %u",
					   mode_cmd->pitches[0], ubwc_pitch[0]);
				goto fail;
			} else {
				min_size = (u64)mode_cmd->offsets[0] + ubwc_size[0] +
					   ubwc_size[1] + ubwc_size[2] + ubwc_size[3];
			}
		} else {
			min_size = (u64)(height - 1) * mode_cmd->pitches[i]
				 + (u64)width * info->cpp[i]
				 + mode_cmd->offsets[i];
		}

		if (bos[i]->size < min_size) {
			ret = UERR(EINVAL, dev, "plane %d too small", i);
			goto fail;
		}

		if (to_msm_bo(bos[i])->flags & MSM_BO_NO_SHARE) {
			ret = UERR(EINVAL, dev, "Cannot map _NO_SHARE to kms vm");
			goto fail;
		}

		msm_fb->base.obj[i] = bos[i];
	}

	drm_helper_mode_fill_fb_struct(dev, fb, info, mode_cmd);

	refcount_set(&msm_fb->dirtyfb, 1);
	mutex_init(&msm_fb->pin_lock);

	ret = drm_framebuffer_init(dev, fb, &msm_framebuffer_funcs);
	if (ret) {
		DRM_DEV_ERROR(dev->dev, "framebuffer init failed: %d\n", ret);
		mutex_destroy(&msm_fb->pin_lock);
		goto fail;
	}

	drm_dbg_state(dev, "create: FB ID: %d (%p)\n", fb->base.id, fb);

	return fb;

fail:
	kfree(msm_fb);

	return ERR_PTR(ret);
}

struct drm_framebuffer *msm_framebuffer_create(struct drm_device *dev,
					       struct drm_file *file,
					       const struct drm_format_info *info,
					       const struct drm_mode_fb_cmd2 *mode_cmd)
{
	struct drm_gem_object *bos[4] = {0};
	struct drm_framebuffer *fb;
	int ret, i, n = info->num_planes;

	for (i = 0; i < n; i++) {
		bos[i] = drm_gem_object_lookup(file, mode_cmd->handles[i]);
		if (!bos[i]) {
			ret = -ENXIO;
			goto out_unref;
		}
	}

	fb = msm_framebuffer_init(dev, info, mode_cmd, bos);
	if (IS_ERR(fb)) {
		ret = PTR_ERR(fb);
		goto out_unref;
	}

	return fb;

out_unref:
	for (i = 0; i < n; i++)
		drm_gem_object_put(bos[i]);
	return ERR_PTR(ret);
}
