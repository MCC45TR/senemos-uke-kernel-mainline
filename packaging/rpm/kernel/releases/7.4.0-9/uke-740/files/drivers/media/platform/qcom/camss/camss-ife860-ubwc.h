/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Lossless QC08C and QC10C storage for the SM7675 IFE860 full outputs.
 * The V4L2 ABI describes one allocation: Y metadata and samples followed
 * by the CbCr metadata and samples. Each section begins on a 4 KiB boundary.
 */
#ifndef QCOM_CAMSS_IFE860_UBWC_H
#define QCOM_CAMSS_IFE860_UBWC_H

#include <linux/align.h>
#include <linux/array_size.h>
#include <linux/errno.h>
#include <linux/limits.h>
#include <linux/math.h>
#include <linux/types.h>
#include <linux/videodev2.h>

#define IFE860_UBWC_MAX_WIDTH 4928
#define IFE860_UBWC_MAX_HEIGHT 4096
#define IFE860_UBWC_SECTION_ALIGNMENT 4096

struct camss_ife860_ubwc_plane {
	u32 stride;
	u32 meta_stride;
	u32 meta_offset;
	u32 data_offset;
	u32 frame_size;
};

struct camss_ife860_ubwc_layout {
	struct camss_ife860_ubwc_plane plane[2];
	u32 sizeimage;
};

static inline bool camss_ife860_is_ubwc(u32 fourcc)
{
	return fourcc == V4L2_PIX_FMT_QC08C || fourcc == V4L2_PIX_FMT_QC10C;
}

static inline int
camss_ife860_ubwc_layout(u32 pixelformat, u32 width, u32 height,
		       struct camss_ife860_ubwc_layout *layout)
{
	u32 stride, scan_align, tile_width, tile_height, offset = 0;
	unsigned int i;

	if (!width || width > IFE860_UBWC_MAX_WIDTH ||
	    !height || height > IFE860_UBWC_MAX_HEIGHT ||
	    (width & 1) || (height & 1))
		return -EINVAL;

	switch (pixelformat) {
	case V4L2_PIX_FMT_QC08C:
		stride = ALIGN(width, 128);
		scan_align = 32;
		tile_width = 32;
		tile_height = 8;
		break;
	case V4L2_PIX_FMT_QC10C:
		stride = DIV_ROUND_UP(width, 192) * 256;
		scan_align = 16;
		tile_width = 48;
		tile_height = 4;
		break;
	default:
		return -EINVAL;
	}

	for (i = 0; i < ARRAY_SIZE(layout->plane); i++) {
		struct camss_ife860_ubwc_plane *plane = &layout->plane[i];
		u32 sample_width = width >> i;
		u32 rows = height >> i;
		u32 meta_rows, meta_size, data_size;

		plane->stride = stride;
		plane->meta_stride = ALIGN(DIV_ROUND_UP(sample_width,
							tile_width >> i), 64);
		meta_rows = ALIGN(DIV_ROUND_UP(rows, tile_height), 16);
		meta_size = ALIGN(plane->meta_stride * meta_rows,
				  IFE860_UBWC_SECTION_ALIGNMENT);
		data_size = ALIGN(stride * ALIGN(rows, scan_align),
				  IFE860_UBWC_SECTION_ALIGNMENT);
		plane->meta_offset = offset;
		plane->data_offset = offset + meta_size;
		plane->frame_size = meta_size + data_size;
		offset += plane->frame_size;
	}

	layout->sizeimage = offset;
	return 0;
}

static inline bool
camss_ife860_ubwc_dma_fits(u64 address, size_t size,
			 const struct camss_ife860_ubwc_layout *layout)
{
	return layout->sizeimage &&
	       IS_ALIGNED(address, IFE860_UBWC_SECTION_ALIGNMENT) &&
	       size >= layout->sizeimage &&
	       address <= U32_MAX - (layout->sizeimage - 1);
}

#endif
