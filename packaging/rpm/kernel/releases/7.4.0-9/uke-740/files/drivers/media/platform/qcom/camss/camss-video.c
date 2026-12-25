// SPDX-License-Identifier: GPL-2.0
/*
 * camss-video.c
 *
 * Qualcomm MSM Camera Subsystem - V4L2 device node
 *
 * Copyright (c) 2013-2015, The Linux Foundation. All rights reserved.
 * Copyright (C) 2015-2018 Linaro Ltd.
 */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/qcom-camss-config.h>
#include <linux/uke-rgb.h>
#include <media/v4l2-event.h>
#include <media/media-entity.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/videobuf2-dma-sg.h>
#include <media/videobuf2-vmalloc.h>

#include "camss-video.h"
#include "camss.h"

#define CAMSS_FRAME_MIN_WIDTH		1
#define CAMSS_FRAME_MAX_WIDTH		8191
#define CAMSS_FRAME_MIN_HEIGHT		1
#define CAMSS_FRAME_MAX_HEIGHT_RDI	8191
#define CAMSS_FRAME_MAX_HEIGHT_PIX	4096
#define IFE860_UBWC_WIDTH_STEP		16
#define IFE860_UBWC_MIN_HEIGHT		4

static int video_fill_ife860_ubwc(struct v4l2_pix_format_mplane *pix, u32 fourcc)
{
	struct camss_ife860_ubwc_layout layout;
	int ret;

	ret = camss_ife860_ubwc_layout(fourcc, pix->width, pix->height, &layout);
	if (ret)
		return ret;

	pix->pixelformat = fourcc;
	pix->num_planes = 1;
	pix->plane_fmt[0].bytesperline = layout.plane[0].stride;
	pix->plane_fmt[0].sizeimage = layout.sizeimage;
	return 0;
}

/* -----------------------------------------------------------------------------
 * Helper functions
 */

/*
 * video_mbus_to_pix_mp - Convert v4l2_mbus_framefmt to v4l2_pix_format_mplane
 * @mbus: v4l2_mbus_framefmt format (input)
 * @pix: v4l2_pix_format_mplane format (output)
 * @f: a pointer to formats array element to be used for the conversion
 * @alignment: bytesperline alignment value
 *
 * Fill the output pix structure with information from the input mbus format.
 *
 * Return 0 on success or a negative error code otherwise
 */
static int video_mbus_to_pix_mp(const struct v4l2_mbus_framefmt *mbus,
				struct v4l2_pix_format_mplane *pix,
				const struct camss_format_info *f,
				unsigned int alignment)
{
	unsigned int i;
	u32 bytesperline;

	if (!alignment)
		alignment = camss_format_get_bpl_alignment(f);

	memset(pix, 0, sizeof(*pix));
	v4l2_fill_pix_format_mplane(pix, mbus);
	pix->pixelformat = f->pixelformat;
	pix->num_planes = f->planes;
	for (i = 0; i < pix->num_planes; i++) {
		bytesperline = pix->width / f->hsub[i].numerator *
			f->hsub[i].denominator * f->bpp[i] / 8;
		bytesperline = roundup(bytesperline, alignment);
		pix->plane_fmt[i].bytesperline = bytesperline;
		pix->plane_fmt[i].sizeimage = pix->height /
				f->vsub[i].numerator * f->vsub[i].denominator *
				bytesperline;
	}

	return 0;
}

static struct v4l2_subdev *video_remote_subdev(struct camss_video *video,
					       u32 *pad)
{
	struct media_pad *remote;

	remote = media_pad_remote_pad_first(&video->pad);

	if (!remote || !is_media_entity_v4l2_subdev(remote->entity))
		return NULL;

	if (pad)
		*pad = remote->index;

	return media_entity_to_v4l2_subdev(remote->entity);
}

static int video_get_subdev_format(struct camss_video *video,
				   struct v4l2_format *format)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_ACTIVE,
	};
	struct v4l2_subdev *subdev;
	u32 fourcc = format->fmt.pix_mp.pixelformat;
	bool ubwc = video->ife860_ubwc && camss_ife860_is_ubwc(fourcc);
	u32 linear = ubwc ? V4L2_PIX_FMT_NV12 : fourcc;
	u32 pad;
	int ret;

	subdev = video_remote_subdev(video, &pad);
	if (subdev == NULL)
		return -EPIPE;

	fmt.pad = pad;

	ret = v4l2_subdev_call(subdev, pad, get_fmt, NULL, &fmt);
	if (ret)
		return ret;

	ret = camss_format_find_format(fmt.format.code, linear,
				       video->formats, video->nformats);
	if (ret < 0)
		return ret;

	format->type = video->type;

	ret = video_mbus_to_pix_mp(&fmt.format, &format->fmt.pix_mp,
				   &video->formats[ret], video->bpl_alignment);
	if (ret || !ubwc)
		return ret;

	return video_fill_ife860_ubwc(&format->fmt.pix_mp, fourcc);
}

/* -----------------------------------------------------------------------------
 * Video queue operations
 */

static int video_queue_setup(struct vb2_queue *q,
	unsigned int *num_buffers, unsigned int *num_planes,
	unsigned int sizes[], struct device *alloc_devs[])
{
	struct camss_video *video = vb2_get_drv_priv(q);
	const struct v4l2_pix_format_mplane *format =
						&video->active_fmt.fmt.pix_mp;
	unsigned int i;

	if (*num_planes) {
		if (*num_planes != format->num_planes)
			return -EINVAL;

		for (i = 0; i < *num_planes; i++)
			if (sizes[i] < format->plane_fmt[i].sizeimage)
				return -EINVAL;

		return 0;
	}

	*num_planes = format->num_planes;

	for (i = 0; i < *num_planes; i++)
		sizes[i] = format->plane_fmt[i].sizeimage;

	return 0;
}

static int video_buf_init(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer,
						   vb);
	const struct v4l2_pix_format_mplane *format =
						&video->active_fmt.fmt.pix_mp;
	struct sg_table *sgt;
	unsigned int i;

	for (i = 0; i < format->num_planes; i++) {
		sgt = vb2_dma_sg_plane_desc(vb, i);
		if (!sgt)
			return -EFAULT;

		buffer->addr[i] = sg_dma_address(sgt->sgl);
	}

	if (format->pixelformat == V4L2_PIX_FMT_NV12 ||
			format->pixelformat == V4L2_PIX_FMT_NV21 ||
			format->pixelformat == V4L2_PIX_FMT_NV16 ||
			format->pixelformat == V4L2_PIX_FMT_NV61)
		buffer->addr[1] = buffer->addr[0] +
				format->plane_fmt[0].bytesperline *
				format->height;

	return 0;
}

static int video_buf_prepare(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	const struct v4l2_pix_format_mplane *format =
						&video->active_fmt.fmt.pix_mp;
	unsigned int i;

	if (video->ife860_ubwc && camss_ife860_is_ubwc(format->pixelformat)) {
		struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer, vb);
		struct sg_table *sgt = vb2_dma_sg_plane_desc(vb, 0);
		struct scatterlist *sg;
		size_t mapped = 0;
		size_t needed = video->ubwc.sizeimage;
		u64 address;

		if (!sgt || !sgt->nents || vb->planes[0].data_offset)
			return -EINVAL;

		address = sg_dma_address(sgt->sgl);
		if (!camss_ife860_ubwc_dma_fits(address, needed, &video->ubwc))
			return -EINVAL;

		for_each_sgtable_dma_sg(sgt, sg, i) {
			if (sg_dma_address(sg) != address + mapped)
				break;
			mapped += min_t(size_t, sg_dma_len(sg), needed - mapped);
			if (mapped == needed)
				break;
		}

		if (mapped != needed)
			return -EINVAL;

		buffer->addr[0] = address;
	}

	for (i = 0; i < format->num_planes; i++) {
		if (format->plane_fmt[i].sizeimage > vb2_plane_size(vb, i))
			return -EINVAL;

		vb2_set_plane_payload(vb, i, format->plane_fmt[i].sizeimage);
	}

	vbuf->field = V4L2_FIELD_NONE;

	return 0;
}

static void video_buf_queue(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer,
						   vb);

	video->ops->queue_buffer(video, buffer);
}

static int video_check_format(struct camss_video *video)
{
	struct v4l2_pix_format_mplane *pix = &video->active_fmt.fmt.pix_mp;
	struct v4l2_format format;
	struct v4l2_pix_format_mplane *sd_pix = &format.fmt.pix_mp;
	int ret;

	sd_pix->pixelformat = pix->pixelformat;
	ret = video_get_subdev_format(video, &format);
	if (ret < 0)
		return ret;

	dev_dbg(video->camss->dev,
		"%s: format is (%ux%u %p4cc/%up field:%u), trying (%ux%u %p4cc/%up field:%u)",
		 video->vdev.name, sd_pix->width, sd_pix->height, &sd_pix->pixelformat,
		 sd_pix->num_planes, sd_pix->field, pix->width, pix->height, &pix->pixelformat,
		 pix->num_planes, pix->field);

	if (pix->pixelformat != sd_pix->pixelformat ||
	    pix->height != sd_pix->height ||
	    pix->width != sd_pix->width ||
	    pix->num_planes != sd_pix->num_planes ||
	    pix->field != format.fmt.pix_mp.field)
		return -EPIPE;

	return 0;
}

static int video_prepare_streaming(struct vb2_queue *q)
{
	struct camss_video *video = vb2_get_drv_priv(q);
	struct video_device *vdev = &video->vdev;
	int ret;

	ret = v4l2_pipeline_pm_get(&vdev->entity);
	if (ret < 0) {
		dev_err(video->camss->dev, "Failed to power up pipeline: %d\n",
			ret);
	}

	return ret;
}

static struct media_pad *video_pipeline_upstream_pad(struct media_entity *entity)
{
	struct media_pad *pad;

	if (!entity->num_pads || !(entity->pads[0].flags & MEDIA_PAD_FL_SINK))
		return NULL;

	pad = media_pad_remote_pad_first(&entity->pads[0]);
	if (!pad || !is_media_entity_v4l2_subdev(pad->entity))
		return NULL;

	return pad;
}

static struct v4l2_subdev *video_pipeline_next_subdev(struct media_entity *entity)
{
	struct media_pad *pad = video_pipeline_upstream_pad(entity);

	return pad ? media_entity_to_v4l2_subdev(pad->entity) : NULL;
}

static struct csid_device *video_stream_csid(struct camss_video *video, u8 *port)
{
	struct camss *camss = video->camss;
	struct media_pad *pad;
	unsigned int i;

	if (camss->res->version != CAMSS_7675)
		return NULL;

	/* The video node is linked to a VFE line, which is fed by a CSID port. */
	pad = video_pipeline_upstream_pad(&video->vdev.entity);
	if (!pad)
		return NULL;

	pad = video_pipeline_upstream_pad(pad->entity);
	if (!pad || pad->index < MSM_CSID_PAD_FIRST_SRC ||
	    pad->index >= MSM_CSID_PADS_NUM)
		return NULL;

	for (i = 0; i < camss->res->csid_num; i++) {
		struct csid_device *csid = &camss->csid[i];

		if (pad->entity != &csid->subdev.entity)
			continue;

		if (!csid->res->is_lite && csid->res->hw_ops->configure_stream_port) {
			*port = pad->index - MSM_CSID_PAD_FIRST_SRC;
			return csid;
		}
		break;
	}

	return NULL;
}

static void video_stop_subdevs(struct camss_video *video,
			       struct media_entity_enum *started,
			       struct csid_device *csid, u8 port)
{
	struct media_entity *entity = &video->vdev.entity;
	struct v4l2_subdev *subdev;
	int ret;

	/* Stop the receivers first, while their input can still provide frames. */
	while ((subdev = video_pipeline_next_subdev(entity))) {
		entity = &subdev->entity;
		if (started && !media_entity_enum_test(started, entity))
			continue;

		if (csid && subdev == &csid->subdev)
			ret = msm_csid_set_stream_port(csid, port, false);
		else
			ret = v4l2_subdev_call(subdev, video, s_stream, 0);
		if (ret && ret != -ENOIOCTLCMD)
			dev_err(video->camss->dev, "Failed to stop %s: %d\n", subdev->name, ret);

		if (csid && subdev == &csid->subdev && csid->active_ports)
			break;
	}
}

/* Image queues share the board's single notification LED. */
static DEFINE_MUTEX(uke_camera_led_lock);
static unsigned int uke_camera_led_users;
static int (*uke_camera_led_set)(bool active);

static void video_uke_camera_led_get(struct camss_video *video)
{
	if (video->camss->res->version != CAMSS_7675 ||
	    !of_machine_is_compatible("xiaomi,uke"))
		return;

	mutex_lock(&uke_camera_led_lock);
	if (video->uke_camera_led_active)
		goto out;
	if (!uke_camera_led_users) {
		uke_camera_led_set = symbol_get(uke_rgb_front_camera_active);
		if (!uke_camera_led_set)
			goto out;
		if (uke_camera_led_set(true)) {
			symbol_put(uke_rgb_front_camera_active);
			uke_camera_led_set = NULL;
			goto out;
		}
	}
	uke_camera_led_users++;
	video->uke_camera_led_active = true;
out:
	mutex_unlock(&uke_camera_led_lock);
}

static void video_uke_camera_led_put(struct camss_video *video)
{
	mutex_lock(&uke_camera_led_lock);
	if (video->uke_camera_led_active) {
		video->uke_camera_led_active = false;
		if (!--uke_camera_led_users) {
			uke_camera_led_set(false);
			symbol_put(uke_rgb_front_camera_active);
			uke_camera_led_set = NULL;
		}
	}
	mutex_unlock(&uke_camera_led_lock);
}

static int video_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct camss_video *video = vb2_get_drv_priv(q);
	struct video_device *vdev = &video->vdev;
	struct media_entity_enum started;
	struct media_entity *entity;
	struct v4l2_subdev *subdev;
	struct csid_device *csid;
	u8 port = 0;
	int ret;

	ret = video_device_pipeline_alloc_start(vdev);
	if (ret < 0) {
		dev_err(video->camss->dev, "Failed to start media pipeline: %d\n", ret);
		goto flush_buffers;
	}

	ret = video_check_format(video);
	if (ret < 0)
		goto stop_pipeline;

	ret = media_entity_enum_init(&started, vdev->entity.graph_obj.mdev);
	if (ret < 0)
		goto stop_pipeline;

	csid = video_stream_csid(video, &port);
	if (csid) {
		mutex_lock(&csid->stream_lock);
		if (csid->active_ports & BIT(port)) {
			ret = -EBUSY;
			goto unlock_csid;
		}
	}

	video_uke_camera_led_get(video);
	entity = &vdev->entity;
	while ((subdev = video_pipeline_next_subdev(entity))) {
		entity = &subdev->entity;
		if (csid && subdev == &csid->subdev)
			ret = msm_csid_set_stream_port(csid, port, true);
		else
			ret = v4l2_subdev_call(subdev, video, s_stream, 1);
		if (ret == -ENOIOCTLCMD)
			continue;
		if (ret < 0)
			goto stop_started;

		media_entity_enum_set(&started, entity);

		/* PHY and sensor are already running for the other CSID port. */
		if (csid && subdev == &csid->subdev && csid->active_ports)
			break;
	}

	if (csid) {
		csid->active_ports |= BIT(port);
		mutex_unlock(&csid->stream_lock);
	}
	media_entity_enum_cleanup(&started);
	return 0;

stop_started:
	video_stop_subdevs(video, &started, csid, port);
	video_uke_camera_led_put(video);
unlock_csid:
	if (csid)
		mutex_unlock(&csid->stream_lock);
	media_entity_enum_cleanup(&started);
stop_pipeline:
	video_device_pipeline_stop(vdev);

flush_buffers:
	video->ops->flush_buffers(video, VB2_BUF_STATE_QUEUED);

	return ret;
}

static void video_stop_streaming(struct vb2_queue *q)
{
	struct camss_video *video = vb2_get_drv_priv(q);
	struct video_device *vdev = &video->vdev;
	struct csid_device *csid;
	u8 port = 0;

	csid = video_stream_csid(video, &port);
	if (csid) {
		mutex_lock(&csid->stream_lock);
		csid->active_ports &= ~BIT(port);
	}

	video_stop_subdevs(video, NULL, csid, port);
	if (csid)
		mutex_unlock(&csid->stream_lock);
	video_device_pipeline_stop(vdev);
	video_uke_camera_led_put(video);

	video->ops->flush_buffers(video, VB2_BUF_STATE_ERROR);
}

static void video_unprepare_streaming(struct vb2_queue *q)
{
	struct camss_video *video = vb2_get_drv_priv(q);
	struct video_device *vdev = &video->vdev;

	v4l2_pipeline_pm_put(&vdev->entity);
}

static const struct vb2_ops msm_video_vb2_q_ops = {
	.queue_setup     = video_queue_setup,
	.buf_init        = video_buf_init,
	.buf_prepare     = video_buf_prepare,
	.buf_queue       = video_buf_queue,
	.prepare_streaming = video_prepare_streaming,
	.start_streaming = video_start_streaming,
	.stop_streaming  = video_stop_streaming,
	.unprepare_streaming = video_unprepare_streaming,
};

/* -----------------------------------------------------------------------------
 * Metadata capture queue operations
 *
 * A metadata capture node follows the image node of its line: the line starts
 * and stops with the image node, and the node only provides buffers. The
 * kernel fills them by CPU, so they are vmalloc backed.
 */

static int video_meta_queue_setup(struct vb2_queue *q,
				  unsigned int *num_buffers,
				  unsigned int *num_planes, unsigned int sizes[],
				  struct device *alloc_devs[])
{
	struct camss_video *video = vb2_get_drv_priv(q);
	unsigned int size = video->active_fmt.fmt.meta.buffersize;

	if (*num_planes)
		return (*num_planes != 1 || sizes[0] < size) ? -EINVAL : 0;

	*num_planes = 1;
	sizes[0] = size;

	return 0;
}

static int video_meta_buf_prepare(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	unsigned int size = video->active_fmt.fmt.meta.buffersize;

	if (vb2_plane_size(vb, 0) < size)
		return -EINVAL;

	vb2_set_plane_payload(vb, 0, size);
	vbuf->field = V4L2_FIELD_NONE;

	return 0;
}

static int video_meta_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct camss_video *video = vb2_get_drv_priv(q);
	int ret;

	if (!video->ops->start_metadata)
		return 0;

	ret = video->ops->start_metadata(video);
	if (ret)
		video->ops->flush_buffers(video, VB2_BUF_STATE_QUEUED);

	return ret;
}

static void video_meta_stop_streaming(struct vb2_queue *q)
{
	struct camss_video *video = vb2_get_drv_priv(q);

	video->ops->flush_buffers(video, VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops msm_video_meta_vb2_q_ops = {
	.queue_setup     = video_meta_queue_setup,
	.buf_prepare     = video_meta_buf_prepare,
	.buf_queue       = video_buf_queue,
	.prepare_streaming = video_prepare_streaming,
	.start_streaming = video_meta_start_streaming,
	.stop_streaming  = video_meta_stop_streaming,
	.unprepare_streaming = video_unprepare_streaming,
};

/*
 * A metadata output buffer is copied to the kernel when it is prepared, so
 * what is validated is what the producer later consumes.
 */
static int video_meta_out_buf_init(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer,
						   vb);

	buffer->meta = kvmalloc(video->active_fmt.fmt.meta.buffersize,
				GFP_KERNEL);

	return buffer->meta ? 0 : -ENOMEM;
}

static void video_meta_out_buf_cleanup(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer,
						   vb);

	kvfree(buffer->meta);
	buffer->meta = NULL;
}

static int video_meta_out_buf_prepare(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct camss_video *video = vb2_get_drv_priv(vb->vb2_queue);
	struct camss_buffer *buffer = container_of(vbuf, struct camss_buffer,
						   vb);
	size_t payload = vb2_get_plane_payload(vb, 0);

	if (payload > video->active_fmt.fmt.meta.buffersize)
		return -EINVAL;

	memcpy(buffer->meta, vb2_plane_vaddr(vb, 0), payload);
	vbuf->field = V4L2_FIELD_NONE;

	if (video->ops->prepare_buffer)
		return video->ops->prepare_buffer(video, buffer);

	return 0;
}

static const struct vb2_ops msm_video_meta_out_vb2_q_ops = {
	.queue_setup     = video_meta_queue_setup,
	.buf_init        = video_meta_out_buf_init,
	.buf_cleanup     = video_meta_out_buf_cleanup,
	.buf_prepare     = video_meta_out_buf_prepare,
	.buf_queue       = video_buf_queue,
	.prepare_streaming = video_prepare_streaming,
	.start_streaming = video_meta_start_streaming,
	.stop_streaming  = video_meta_stop_streaming,
	.unprepare_streaming = video_unprepare_streaming,
};

/* -----------------------------------------------------------------------------
 * V4L2 ioctls
 */

static int video_querycap(struct file *file, void *fh,
			  struct v4l2_capability *cap)
{
	strscpy(cap->driver, "qcom-camss", sizeof(cap->driver));
	strscpy(cap->card, "Qualcomm Camera Subsystem", sizeof(cap->card));

	return 0;
}

static int video_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	struct camss_video *video = video_drvdata(file);
	bool has_nv12 = false;
	int i, j, k;
	u32 mcode = f->mbus_code;

	if (f->type != video->type)
		return -EINVAL;

	if (f->index >= video->nformats + (video->ife860_ubwc ? 2 : 0))
		return -EINVAL;

	/*
	 * Find index "i" of "k"th unique pixelformat in formats array.
	 *
	 * If f->mbus_code passed to video_enum_fmt() is not zero, a device
	 * with V4L2_CAP_IO_MC capability restricts enumeration to only the
	 * pixel formats that can be produced from that media bus code.
	 * This is implemented by skipping video->formats[] entries with
	 * code != f->mbus_code (if f->mbus_code is not zero).
	 * If the f->mbus_code passed to video_enum_fmt() is not supported,
	 * -EINVAL is returned.
	 * If f->mbus_code is zero, all the pixel formats are enumerated.
	 */
	k = -1;
	for (i = 0; i < video->nformats; i++) {
		if (mcode != 0 && video->formats[i].code != mcode)
			continue;

		if (video->formats[i].pixelformat == V4L2_PIX_FMT_NV12)
			has_nv12 = true;

		for (j = 0; j < i; j++) {
			if (mcode != 0 && video->formats[j].code != mcode)
				continue;
			if (video->formats[i].pixelformat ==
					video->formats[j].pixelformat)
				break;
		}

		if (j == i)
			k++;

		if (k == f->index)
			break;
	}

	if (video->ife860_ubwc && has_nv12 && i == video->nformats &&
	    (f->index == k + 1 || f->index == k + 2)) {
		f->pixelformat = f->index == k + 1 ? V4L2_PIX_FMT_QC08C : V4L2_PIX_FMT_QC10C;
		return 0;
	}

	if (k == -1 || k < f->index)
		/*
		 * All the unique pixel formats matching the arguments
		 * have been enumerated (k >= 0 and f->index > 0), or
		 * no pixel formats match the non-zero f->mbus_code (k == -1).
		 */
		return -EINVAL;

	f->pixelformat = video->formats[i].pixelformat;

	return 0;
}

static int video_enum_framesizes(struct file *file, void *fh,
				 struct v4l2_frmsizeenum *fsize)
{
	struct camss_video *video = video_drvdata(file);
	int i;

	if (fsize->index)
		return -EINVAL;

	if (video->ife860_ubwc && camss_ife860_is_ubwc(fsize->pixel_format)) {
		fsize->type = V4L2_FRMSIZE_TYPE_STEPWISE;
		fsize->stepwise.min_width = IFE860_UBWC_WIDTH_STEP;
		fsize->stepwise.max_width = IFE860_UBWC_MAX_WIDTH;
		fsize->stepwise.step_width = IFE860_UBWC_WIDTH_STEP;
		fsize->stepwise.min_height = IFE860_UBWC_MIN_HEIGHT;
		fsize->stepwise.max_height = IFE860_UBWC_MAX_HEIGHT;
		fsize->stepwise.step_height = 2;
		return 0;
	}

	/* Only accept pixel format present in the formats[] table */
	for (i = 0; i < video->nformats; i++) {
		if (video->formats[i].pixelformat == fsize->pixel_format)
			break;
	}

	if (i == video->nformats)
		return -EINVAL;

	fsize->type = V4L2_FRMSIZE_TYPE_CONTINUOUS;
	fsize->stepwise.min_width = CAMSS_FRAME_MIN_WIDTH;
	fsize->stepwise.max_width = CAMSS_FRAME_MAX_WIDTH;
	fsize->stepwise.min_height = CAMSS_FRAME_MIN_HEIGHT;
	fsize->stepwise.max_height = (video->line_based) ?
		CAMSS_FRAME_MAX_HEIGHT_PIX : CAMSS_FRAME_MAX_HEIGHT_RDI;
	fsize->stepwise.step_width = 1;
	fsize->stepwise.step_height = 1;

	return 0;
}

static int video_g_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camss_video *video = video_drvdata(file);

	*f = video->active_fmt;

	return 0;
}

static int __video_try_fmt(struct camss_video *video, struct v4l2_format *f)
{
	unsigned int alignment = video->bpl_alignment;
	struct v4l2_pix_format_mplane *pix_mp;
	const struct camss_format_info *fi;
	struct v4l2_plane_pix_format *p;
	u32 bytesperline[3] = { 0 };
	u32 sizeimage[3] = { 0 };
	u32 width, height;
	u32 bpl, lines, requested_stride;
	bool ubwc;
	u32 fourcc, linear;
	int i, j;

	pix_mp = &f->fmt.pix_mp;
	fourcc = pix_mp->pixelformat;
	ubwc = video->ife860_ubwc && camss_ife860_is_ubwc(fourcc);
	linear = ubwc ? V4L2_PIX_FMT_NV12 : fourcc;
	requested_stride = pix_mp->num_planes == 1 ? pix_mp->plane_fmt[0].bytesperline : 0;

	if (video->line_based)
		for (i = 0; i < pix_mp->num_planes && i < 3; i++) {
			p = &pix_mp->plane_fmt[i];
			bytesperline[i] = clamp_t(u32, p->bytesperline,
						  1, 65528);
			sizeimage[i] = clamp_t(u32, p->sizeimage,
					       bytesperline[i],
					       bytesperline[i] * CAMSS_FRAME_MAX_HEIGHT_PIX);
		}

	for (j = 0; j < video->nformats; j++)
		if (linear == video->formats[j].pixelformat)
			break;

	if (j == video->nformats)
		j = 0; /* default format */

	fi = &video->formats[j];
	width = pix_mp->width;
	height = pix_mp->height;

	if (!alignment)
		alignment = camss_format_get_bpl_alignment(fi);

	memset(pix_mp, 0, sizeof(*pix_mp));

	pix_mp->pixelformat = fi->pixelformat;
	pix_mp->width = clamp_t(u32, width, 1, CAMSS_FRAME_MAX_WIDTH);
	pix_mp->height = clamp_t(u32, height, 1, CAMSS_FRAME_MAX_HEIGHT_RDI);
	pix_mp->num_planes = fi->planes;
	for (i = 0; i < pix_mp->num_planes; i++) {
		bpl = pix_mp->width / fi->hsub[i].numerator *
			fi->hsub[i].denominator * fi->bpp[i] / 8;
		bpl = roundup(bpl, alignment);
		if (video->rdi860_padded_raw10 &&
		    camss_rdi860_packed_raw10(pix_mp->pixelformat) &&
		    !(pix_mp->width % 4) && requested_stride > bpl)
			bpl = ALIGN(min_t(u32, requested_stride, 65520), 16);
		pix_mp->plane_fmt[i].bytesperline = bpl;
		pix_mp->plane_fmt[i].sizeimage = pix_mp->height /
			fi->vsub[i].numerator * fi->vsub[i].denominator * bpl;
	}

	pix_mp->field = V4L2_FIELD_NONE;
	pix_mp->colorspace = V4L2_COLORSPACE_SRGB;
	pix_mp->flags = 0;
	pix_mp->ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(pix_mp->colorspace);
	pix_mp->quantization = V4L2_MAP_QUANTIZATION_DEFAULT(true,
					pix_mp->colorspace, pix_mp->ycbcr_enc);
	pix_mp->xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(pix_mp->colorspace);

	if (ubwc) {
		/* The full VFE pixel pad crops to a 16-pixel horizontal step. */
		width = clamp_t(u32, width, IFE860_UBWC_WIDTH_STEP, IFE860_UBWC_MAX_WIDTH);
		height = clamp_t(u32, height, IFE860_UBWC_MIN_HEIGHT, IFE860_UBWC_MAX_HEIGHT);
		pix_mp->width = round_down(width, IFE860_UBWC_WIDTH_STEP);
		pix_mp->height = round_down(height, 2);
		return video_fill_ife860_ubwc(pix_mp, fourcc);
	}

	if (video->line_based)
		for (i = 0; i < pix_mp->num_planes; i++) {
			p = &pix_mp->plane_fmt[i];
			p->bytesperline = clamp_t(u32, p->bytesperline,
						  1, 65528);
			p->sizeimage = clamp_t(u32, p->sizeimage,
					       p->bytesperline,
					       p->bytesperline * CAMSS_FRAME_MAX_HEIGHT_PIX);
			lines = p->sizeimage / p->bytesperline;

			if (p->bytesperline < bytesperline[i])
				p->bytesperline = roundup(bytesperline[i], alignment);

			if (p->sizeimage < p->bytesperline * lines)
				p->sizeimage = p->bytesperline * lines;

			if (p->sizeimage < sizeimage[i])
				p->sizeimage = sizeimage[i];
		}

	return 0;
}

static int video_try_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camss_video *video = video_drvdata(file);

	return __video_try_fmt(video, f);
}

static int video_s_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camss_video *video = video_drvdata(file);
	int ret;

	if (vb2_is_busy(&video->vb2_q))
		return -EBUSY;

	ret = __video_try_fmt(video, f);
	if (ret < 0)
		return ret;

	if (video->ife860_ubwc && camss_ife860_is_ubwc(f->fmt.pix_mp.pixelformat)) {
		ret = camss_ife860_ubwc_layout(f->fmt.pix_mp.pixelformat,
					      f->fmt.pix_mp.width, f->fmt.pix_mp.height,
					      &video->ubwc);
		if (ret)
			return ret;
	}

	video->active_fmt = *f;

	return 0;
}

static int video_enum_input(struct file *file, void *fh,
			    struct v4l2_input *input)
{
	if (input->index > 0)
		return -EINVAL;

	strscpy(input->name, "camera", sizeof(input->name));
	input->type = V4L2_INPUT_TYPE_CAMERA;

	return 0;
}

static int video_g_input(struct file *file, void *fh, unsigned int *input)
{
	*input = 0;

	return 0;
}

static int video_s_input(struct file *file, void *fh, unsigned int input)
{
	return input == 0 ? 0 : -EINVAL;
}

/* vb2_fop_release() frees the first member after stopping the stream. */
struct camss_pix_fh {
	struct v4l2_fh fh;
	u64 last_eof;
	u32 last_csid;
	bool timing;
};

static int camss_video_open(struct file *file)
{
	struct camss_video *video = video_drvdata(file);
	struct camss_pix_fh *pix;

	if (!video->ipp_timing)
		return v4l2_fh_open(file);

	pix = kzalloc_obj(*pix);
	if (!pix)
		return -ENOMEM;
	v4l2_fh_init(&pix->fh, video_devdata(file));
	v4l2_fh_add(&pix->fh, file);
	return 0;
}

static int camss_timing_add(struct v4l2_subscribed_event *sev, unsigned int elems)
{
	struct camss_pix_fh *pix = container_of(sev->fh, struct camss_pix_fh, fh);

	WRITE_ONCE(pix->timing, true);
	return 0;
}

static void camss_timing_del(struct v4l2_subscribed_event *sev)
{
	struct camss_pix_fh *pix = container_of(sev->fh, struct camss_pix_fh, fh);

	WRITE_ONCE(pix->timing, false);
}

static const struct v4l2_subscribed_event_ops camss_timing_ops = {
	.add = camss_timing_add,
	.del = camss_timing_del,
};

static int camss_video_subscribe(struct v4l2_fh *fh,
				 const struct v4l2_event_subscription *sub)
{
	struct camss_video *video = video_get_drvdata(fh->vdev);

	if (!video->ipp_timing || sub->type != V4L2_EVENT_CAMSS_IPP_TIMING ||
	    sub->id || sub->flags)
		return -EINVAL;

	return v4l2_event_subscribe(fh, sub, 16, &camss_timing_ops);
}

void camss_video_ipp_done(struct camss_video *video, struct csid_device *csid,
			  const struct camss_buffer *buf)
{
	struct v4l2_event event = { .type = V4L2_EVENT_CAMSS_IPP_TIMING };
	struct camss_ipp_timing timing = {};
	struct camss_pix_fh *pix;
	struct v4l2_fh *owner;

	/* The capture queue owns this fh until all buffers have returned. */
	owner = READ_ONCE(video->vb2_q.owner);
	if (!owner)
		return;
	pix = container_of(owner, struct camss_pix_fh, fh);
	if (!READ_ONCE(pix->timing))
		return;

	timing.completion_ns = buf->vb.vb2_buf.timestamp;
	timing.completion_boot_ns = ktime_mono_to_any(timing.completion_ns, TK_OFFS_BOOT);
	timing.sequence = buf->vb.sequence;
	timing.index = buf->vb.vb2_buf.index;
	timing.csid = csid->id;
	csid_7675_ipp_timing(csid, &timing);

	/*
	 * DMA completion can fall on either side of the EOF latch update.
	 * A stable snapshot alone does not prove that the interval is new.
	 * The VFE output lock serializes these per-handle observations.
	 */
	if (!timing.sequence || timing.csid != pix->last_csid) {
		pix->last_eof = 0;
		pix->last_csid = timing.csid;
	}
	if (timing.flags & CAMSS_IPP_TIMING_VALID) {
		u64 last = pix->last_eof;

		if (timing.eof_ticks > last)
			pix->last_eof = timing.eof_ticks;
		if (last && timing.previous_eof_ticks != last) {
			timing.sof_ticks = 0;
			timing.eof_ticks = 0;
			timing.previous_eof_ticks = 0;
			timing.flags = 0;
		}
	}

	static_assert(sizeof(timing) == sizeof(event.u.data), "Unexpected IPP event size");
	memcpy(event.u.data, &timing, sizeof(timing));
	v4l2_event_queue_fh(owner, &event);
}

static const struct v4l2_ioctl_ops msm_vid_ioctl_ops = {
	.vidioc_subscribe_event		= camss_video_subscribe,
	.vidioc_unsubscribe_event	= v4l2_event_unsubscribe,
	.vidioc_querycap		= video_querycap,
	.vidioc_enum_fmt_vid_cap	= video_enum_fmt,
	.vidioc_enum_framesizes		= video_enum_framesizes,
	.vidioc_g_fmt_vid_cap_mplane	= video_g_fmt,
	.vidioc_s_fmt_vid_cap_mplane	= video_s_fmt,
	.vidioc_try_fmt_vid_cap_mplane	= video_try_fmt,
	.vidioc_reqbufs			= vb2_ioctl_reqbufs,
	.vidioc_querybuf		= vb2_ioctl_querybuf,
	.vidioc_qbuf			= vb2_ioctl_qbuf,
	.vidioc_expbuf			= vb2_ioctl_expbuf,
	.vidioc_dqbuf			= vb2_ioctl_dqbuf,
	.vidioc_create_bufs		= vb2_ioctl_create_bufs,
	.vidioc_prepare_buf		= vb2_ioctl_prepare_buf,
	.vidioc_streamon		= vb2_ioctl_streamon,
	.vidioc_streamoff		= vb2_ioctl_streamoff,
	.vidioc_enum_input		= video_enum_input,
	.vidioc_g_input			= video_g_input,
	.vidioc_s_input			= video_s_input,
};

static int video_meta_enum_fmt(struct file *file, void *fh,
			       struct v4l2_fmtdesc *f)
{
	struct camss_video *video = video_drvdata(file);

	if (f->index || f->type != video->type)
		return -EINVAL;

	f->pixelformat = video->active_fmt.fmt.meta.dataformat;

	return 0;
}

/* The metadata format is fixed: G, S and TRY all return it */
static int video_meta_g_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camss_video *video = video_drvdata(file);

	if (f->type != video->type)
		return -EINVAL;

	memset(&f->fmt.meta, 0, sizeof(f->fmt.meta));
	f->fmt.meta.dataformat = video->active_fmt.fmt.meta.dataformat;
	f->fmt.meta.buffersize = video->active_fmt.fmt.meta.buffersize;

	return 0;
}

static const struct v4l2_ioctl_ops msm_vid_meta_ioctl_ops = {
	.vidioc_querycap		= video_querycap,
	.vidioc_enum_fmt_meta_cap	= video_meta_enum_fmt,
	.vidioc_g_fmt_meta_cap		= video_meta_g_fmt,
	.vidioc_s_fmt_meta_cap		= video_meta_g_fmt,
	.vidioc_try_fmt_meta_cap	= video_meta_g_fmt,
	.vidioc_reqbufs			= vb2_ioctl_reqbufs,
	.vidioc_querybuf		= vb2_ioctl_querybuf,
	.vidioc_qbuf			= vb2_ioctl_qbuf,
	.vidioc_expbuf			= vb2_ioctl_expbuf,
	.vidioc_dqbuf			= vb2_ioctl_dqbuf,
	.vidioc_create_bufs		= vb2_ioctl_create_bufs,
	.vidioc_prepare_buf		= vb2_ioctl_prepare_buf,
	.vidioc_streamon		= vb2_ioctl_streamon,
	.vidioc_streamoff		= vb2_ioctl_streamoff,
};

static const struct v4l2_ioctl_ops msm_vid_meta_out_ioctl_ops = {
	.vidioc_querycap		= video_querycap,
	.vidioc_enum_fmt_meta_out	= video_meta_enum_fmt,
	.vidioc_g_fmt_meta_out		= video_meta_g_fmt,
	.vidioc_s_fmt_meta_out		= video_meta_g_fmt,
	.vidioc_try_fmt_meta_out	= video_meta_g_fmt,
	.vidioc_reqbufs			= vb2_ioctl_reqbufs,
	.vidioc_querybuf		= vb2_ioctl_querybuf,
	.vidioc_qbuf			= vb2_ioctl_qbuf,
	.vidioc_expbuf			= vb2_ioctl_expbuf,
	.vidioc_dqbuf			= vb2_ioctl_dqbuf,
	.vidioc_create_bufs		= vb2_ioctl_create_bufs,
	.vidioc_prepare_buf		= vb2_ioctl_prepare_buf,
	.vidioc_streamon		= vb2_ioctl_streamon,
	.vidioc_streamoff		= vb2_ioctl_streamoff,
};

/* -----------------------------------------------------------------------------
 * V4L2 file operations
 */

static const struct v4l2_file_operations msm_vid_fops = {
	.owner          = THIS_MODULE,
	.unlocked_ioctl = video_ioctl2,
	.open           = camss_video_open,
	.release        = vb2_fop_release,
	.poll           = vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
	.read		= vb2_fop_read,
};

/* -----------------------------------------------------------------------------
 * CAMSS video core
 */

static void msm_video_release(struct video_device *vdev)
{
	struct camss_video *video = video_get_drvdata(vdev);

	media_entity_cleanup(&vdev->entity);

	mutex_destroy(&video->q_lock);
	mutex_destroy(&video->lock);

	if (atomic_dec_and_test(&video->camss->ref_count))
		camss_delete(video->camss);
}

/*
 * msm_video_init_format - Helper function to initialize format
 * @video: struct camss_video
 *
 * Initialize pad format with default value.
 *
 * Return 0 on success or a negative error code otherwise
 */
static int msm_video_init_format(struct camss_video *video)
{
	int ret;
	struct v4l2_format format = {
		.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
		.fmt.pix_mp = {
			.width = 1920,
			.height = 1080,
			.pixelformat = video->formats[0].pixelformat,
		},
	};

	ret = __video_try_fmt(video, &format);
	if (ret < 0)
		return ret;

	video->active_fmt = format;

	return 0;
}

/*
 * msm_video_register - Register a video device node
 * @video: struct camss_video
 * @v4l2_dev: V4L2 device
 * @name: name to be used for the video device node
 *
 * Initialize and register a video device node to a V4L2 device. Also
 * initialize the vb2 queue.
 *
 * Return 0 on success or a negative error code otherwise
 */

int msm_video_register(struct camss_video *video, struct v4l2_device *v4l2_dev,
		       const char *name)
{
	bool meta_out = video->type == V4L2_BUF_TYPE_META_OUTPUT;
	bool meta = meta_out || video->type == V4L2_BUF_TYPE_META_CAPTURE;
	struct media_pad *pad = &video->pad;
	struct video_device *vdev;
	struct vb2_queue *q;
	int ret;

	vdev = &video->vdev;

	mutex_init(&video->q_lock);

	q = &video->vb2_q;
	q->drv_priv = video;
	q->mem_ops = meta ? &vb2_vmalloc_memops : &vb2_dma_sg_memops;
	if (meta_out)
		q->ops = &msm_video_meta_out_vb2_q_ops;
	else if (meta)
		q->ops = &msm_video_meta_vb2_q_ops;
	else
		q->ops = &msm_video_vb2_q_ops;
	q->type = meta ? video->type : V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	q->io_modes = meta ? VB2_DMABUF | VB2_MMAP :
			     VB2_DMABUF | VB2_MMAP | VB2_READ;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->buf_struct_size = sizeof(struct camss_buffer);
	q->dev = video->camss->dev;
	q->lock = &video->q_lock;
	ret = vb2_queue_init(q);
	if (ret < 0) {
		dev_err(v4l2_dev->dev, "Failed to init vb2 queue: %d\n", ret);
		goto error_vb2_init;
	}

	pad->flags = meta_out ? MEDIA_PAD_FL_SOURCE : MEDIA_PAD_FL_SINK;
	ret = media_entity_pads_init(&vdev->entity, 1, pad);
	if (ret < 0) {
		dev_err(v4l2_dev->dev, "Failed to init video entity: %d\n",
			ret);
		goto error_vb2_init;
	}

	mutex_init(&video->lock);

	if (meta) {
		/* dataformat and buffersize are set by the producer */
		video->active_fmt.type = video->type;
	} else {
		ret = msm_video_init_format(video);
		if (ret < 0) {
			dev_err(v4l2_dev->dev, "Failed to init format: %d\n",
				ret);
			goto error_video_register;
		}
	}

	vdev->fops = &msm_vid_fops;
	if (meta_out) {
		vdev->device_caps = V4L2_CAP_META_OUTPUT | V4L2_CAP_STREAMING |
				    V4L2_CAP_IO_MC;
		vdev->ioctl_ops = &msm_vid_meta_out_ioctl_ops;
	} else if (meta) {
		vdev->device_caps = V4L2_CAP_META_CAPTURE | V4L2_CAP_STREAMING |
				    V4L2_CAP_IO_MC;
		vdev->ioctl_ops = &msm_vid_meta_ioctl_ops;
	} else {
		vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE_MPLANE |
				    V4L2_CAP_STREAMING | V4L2_CAP_READWRITE |
				    V4L2_CAP_IO_MC;
		vdev->ioctl_ops = &msm_vid_ioctl_ops;
	}
	vdev->release = msm_video_release;
	vdev->v4l2_dev = v4l2_dev;
	vdev->vfl_dir = meta_out ? VFL_DIR_TX : VFL_DIR_RX;
	vdev->queue = &video->vb2_q;
	vdev->lock = &video->lock;
	strscpy(vdev->name, name, sizeof(vdev->name));

	video_set_drvdata(vdev, video);
	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret < 0) {
		dev_err(v4l2_dev->dev, "Failed to register video device: %d\n",
			ret);
		goto error_video_register;
	}

	atomic_inc(&video->camss->ref_count);

	return 0;

error_video_register:
	media_entity_cleanup(&vdev->entity);
	mutex_destroy(&video->lock);
error_vb2_init:
	mutex_destroy(&video->q_lock);

	return ret;
}

void msm_video_unregister(struct camss_video *video)
{
	atomic_inc(&video->camss->ref_count);
	vb2_video_unregister_device(&video->vdev);
	atomic_dec(&video->camss->ref_count);
}
