// SPDX-License-Identifier: GPL-2.0
/*
 * Qualcomm MSM Camera Subsystem - VFE (Video Front End) Module 780
 *
 * Copyright (c) 2024 Qualcomm Technologies, Inc.
 */

#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/of.h>
#include <linux/string.h>

#include <linux/qcom-camss-config.h>

#include "camss.h"
#include "camss-csid-gen3.h"
#include "camss-vfe.h"
#include "camss-vfe-880-pp.h"
#include "camss-frame-trace.h"

typedef enum {
	VFE_WM_VIDEO_FULL_Y = 0,
	VFE_WM_VIDEO_FULL_C,
	VFE_WM_VIDEO_DS_4,
	VFE_WM_VIDEO_DS_16,
	VFE_WM_DISPLAY_FULL_Y,
	VFE_WM_DISPLAY_FULL_C,
	VFE_WM_DISPLAY_DS_4,
	VFE_WM_DISPLAY_DS_16,
	VFE_WM_FD_Y,
	VFE_WM_FD_C,
	VFE_WM_PIXEL_RAW,
	VFE_WM_STATS_AEC_BE,
	VFE_WM_STATS_AEC_BHIST,
	VFE_WM_STATS_TINTLESS_BG,
	VFE_WM_STATS_AWB_BG,
	VFE_WM_STATS_AWB_BFW,
	VFE_WM_STATS_BF,
	VFE_WM_STATS_GTM_BHIST,
	VFE_WM_STATS_RS,
	VFE_WM_STATS_IHIST,
	VFE_WM_PDAF_2PD,
	VFE_WM_PDAF_PREPROCESS_2PD,
	VFE_WM_PDAF_PARSED,
	VFE_WM_RDI0,
	VFE_WM_RDI1,
	VFE_WM_RDI2,
	VFE_WM_LTM,
	VFE_WM_STATS_ALSC,
}vfe_wm_t;

typedef enum {
	VFE_LITE_WM_RDI0 = 0,
	VFE_LITE_WM_RDI1,
	VFE_LITE_WM_RDI2,
	VFE_LITE_WM_RDI3,
	VFE_LITE_WM_PREPROCESS_RAW,
	VFE_LITE_WM_STATS_BG,
} vfe_lite_wm_t;

#define BUS_REG_BASE (vfe_is_lite(vfe) ? 0x200 : 0xC00)

#define IS_VFE_860_LITE(vfe) \
    ((vfe)->camss->res->version == CAMSS_7675 && vfe_is_lite(vfe))

#define VFE_BUS_WM_TEST_BUS_CTRL \
    (BUS_REG_BASE + (IS_VFE_860_LITE(vfe) ? 0x194 : 0xDC))

#define VFE_BUS_WM_CGC_OVERRIDE		(BUS_REG_BASE + 0x08)
#define		WM_CGC_OVERRIDE_ALL		(0x7FFFFFF)
#define VFE_BUS_UBWC_STATIC_CTRL		(BUS_REG_BASE + 0x58)
#define		IFE860_UBWC_LPDDR5X		0x1036

#define VFE_BUS_WM_CFG(n)		(BUS_REG_BASE + 0x200 + (n) * 0x100)
#define		WM_CFG_EN			BIT(0)
#define		WM_VIR_FRM_EN			BIT(1)
#define		WM_CFG_MODE			BIT(16)
#define VFE_BUS_WM_IMAGE_ADDR(n)	(BUS_REG_BASE + 0x204 + (n) * 0x100)
#define VFE_BUS_WM_FRAME_INCR(n)	(BUS_REG_BASE + 0x208 + (n) * 0x100)
#define VFE_BUS_WM_IMAGE_CFG_0(n)	(BUS_REG_BASE + 0x20c + (n) * 0x100)
#define		WM_IMAGE_CFG_0_DEFAULT_WIDTH	(0xFFFF)
#define VFE_BUS_WM_IMAGE_CFG_1(n)	(BUS_REG_BASE + 0x210 + (n) * 0x100)
#define VFE_BUS_WM_IMAGE_CFG_2(n)	(BUS_REG_BASE + 0x214 + (n) * 0x100)
#define		WM_IMAGE_CFG_2_DEFAULT_STRIDE	(0xFFFF)
#define VFE_BUS_WM_PACKER_CFG(n)	(BUS_REG_BASE + 0x218 + (n) * 0x100)

#define VFE_BUS_WM_IRQ_SUBSAMPLE_PERIOD(n)	(BUS_REG_BASE + 0x230 + (n) * 0x100)
#define VFE_BUS_WM_IRQ_SUBSAMPLE_PATTERN(n)	(BUS_REG_BASE + 0x234 + (n) * 0x100)
#define VFE_BUS_WM_FRAMEDROP_PERIOD(n)		(BUS_REG_BASE + 0x238 + (n) * 0x100)
#define VFE_BUS_WM_FRAMEDROP_PATTERN(n)		(BUS_REG_BASE + 0x23c + (n) * 0x100)

#define VFE_BUS_WM_MMU_PREFETCH_CFG(n)		(BUS_REG_BASE + 0x260 + (n) * 0x100)
#define VFE_BUS_WM_MMU_PREFETCH_MAX_OFFSET(n)	(BUS_REG_BASE + 0x264 + (n) * 0x100)
#define VFE_BUS_WM_ADDR_STATUS_0(n)	(BUS_REG_BASE + 0x278 + (n) * 0x100)

#define VFE_BUS_WM_UBWC_META_ADDR(n)	(BUS_REG_BASE + 0x240 + (n) * 0x100)
#define VFE_BUS_WM_UBWC_META_CFG(n)	(BUS_REG_BASE + 0x244 + (n) * 0x100)
#define VFE_BUS_WM_UBWC_MODE_CFG(n)	(BUS_REG_BASE + 0x248 + (n) * 0x100)
#define		WM_UBWC_EN			BIT(0)
#define		WM_UBWC_COMP_EN			BIT(1)
#define		WM_UBWC_CHROMA			BIT(4)
#define		WM_UBWC_TP10			BIT(5)
#define VFE_BUS_WM_UBWC_CTRL_2(n)	(BUS_REG_BASE + 0x250 + (n) * 0x100)
#define		WM_UBWC_LOSSLESS_V2		2
#define VFE_BUS_WM_UBWC_LOSSY_THRESH_0(n)	(BUS_REG_BASE + 0x254 + (n) * 0x100)
#define VFE_BUS_WM_UBWC_LOSSY_THRESH_1(n)	(BUS_REG_BASE + 0x258 + (n) * 0x100)
#define VFE_BUS_WM_UBWC_LOSSY_VAR(n)	(BUS_REG_BASE + 0x25c + (n) * 0x100)
#define VFE_BUS_WM_FULL_ADDR_CFG		(BUS_REG_BASE + 0x270)

static bool vfe_780_output_is_ubwc(const struct vfe_output *output)
{
	return output->video_out.ife860_ubwc &&
	       camss_ife860_is_ubwc(output->video_out.active_fmt.fmt.pix_mp.pixelformat);
}

static bool vfe_780_uses_nv12_pipe(const struct vfe_line *line)
{
	const struct vfe_output *output = &line->output[0];

	return line->is_pix &&
	       (output->video_out.active_fmt.fmt.pix_mp.pixelformat == V4L2_PIX_FMT_NV12 ||
		vfe_780_output_is_ubwc(output));
}

/* Called under output_lock, before retiring or reprogramming a queued slot. */
void vfe_780_trace_rdi_done(struct vfe_device *vfe, struct vfe_line *line)
{
	struct vfe_output *output = &line->output[0];
	unsigned int slot;
	u8 present = 0, matched = 0;
	u32 consumed;

	if (output->state != VFE_OUTPUT_ON || output->wm_num != 1)
		return;

	consumed = readl(vfe->base + VFE_BUS_WM_ADDR_STATUS_0(output->wm[0].bus_client));
	for (slot = 0; slot < ARRAY_SIZE(output->buf); slot++) {
		struct camss_buffer *buf = output->buf[slot];

		if (!buf)
			continue;
		present |= BIT(slot);
		if (consumed == ((u32)buf->addr[0] >> 8))
			matched |= BIT(slot);
	}

	trace_camss_7675_rdi_done(vfe->id, line->id, output->sequence, present, matched);
}

/* Each write master of the PIX output writes one plane: Y, then CbCr at half height */
static void vfe_output_start_pix(struct vfe_device *vfe, struct vfe_output *output)
{
	struct v4l2_pix_format_mplane *pix = &output->video_out.active_fmt.fmt.pix_mp;
	bool ubwc = vfe_780_output_is_ubwc(output);
	bool ten_bit = ubwc && pix->pixelformat == V4L2_PIX_FMT_QC10C;
	bool uhd = pix->width >= 3840 && pix->height >= 2160;
	u32 packer = ten_bit ? VFE_BUS_WM_PACKER_FMT_V3_TP_10
			     : VFE_BUS_WM_PACKER_FMT_V3_PLAIN_8_LSB_MSB_10;
	unsigned int i;

	if (ubwc) {
		u32 ctrl = readl(vfe->base + VFE_BUS_UBWC_STATIC_CTRL);

		writel(ctrl | IFE860_UBWC_LPDDR5X, vfe->base + VFE_BUS_UBWC_STATIC_CTRL);

		/* Both full write masters use a zero byte offset for 4 KiB addresses. */
		writel(0, vfe->base + VFE_BUS_WM_FULL_ADDR_CFG);
	}

	for (i = 0; i < output->wm_num; i++) {
		u8 wm = output->wm[i].bus_client;
		u8 plane = output->wm[i].plane;

		writel((pix->height >> plane) << 16 | pix->width,
		       vfe->base + VFE_BUS_WM_IMAGE_CFG_0(wm));
		writel(0, vfe->base + VFE_BUS_WM_IMAGE_CFG_1(wm));
		writel(pix->plane_fmt[0].bytesperline,
		       vfe->base + VFE_BUS_WM_IMAGE_CFG_2(wm));
		writel(packer, vfe->base + VFE_BUS_WM_PACKER_CFG(wm));

		if (ubwc) {
			const struct camss_ife860_ubwc_plane *layout =
				&output->video_out.ubwc.plane[plane];
			u32 mode = WM_UBWC_EN | WM_UBWC_COMP_EN;
			u32 threshold0 = 0x06210022;
			u32 threshold1 = uhd ? 0x808 : 0xe0e;

			if (plane)
				mode |= WM_UBWC_CHROMA;
			if (ten_bit) {
				mode |= WM_UBWC_TP10;
				threshold0 = 0x08440000;
				threshold1 = uhd ? 0x00040406 : 0x00060608;
			}

			/* Follow the SM7675 lossless CamX profile on the full bus. */
			writel(layout->meta_stride, vfe->base + VFE_BUS_WM_UBWC_META_CFG(wm));
			writel(WM_UBWC_LOSSLESS_V2, vfe->base + VFE_BUS_WM_UBWC_CTRL_2(wm));
			writel(threshold0, vfe->base + VFE_BUS_WM_UBWC_LOSSY_THRESH_0(wm));
			writel(threshold1, vfe->base + VFE_BUS_WM_UBWC_LOSSY_THRESH_1(wm));
			writel(0, vfe->base + VFE_BUS_WM_UBWC_LOSSY_VAR(wm));
			writel(layout->frame_size >> 8, vfe->base + VFE_BUS_WM_FRAME_INCR(wm));
			writel(mode, vfe->base + VFE_BUS_WM_UBWC_MODE_CFG(wm));
		}

		/* no dropped frames, one irq per frame */
		writel(0, vfe->base + VFE_BUS_WM_FRAMEDROP_PERIOD(wm));
		writel(1, vfe->base + VFE_BUS_WM_FRAMEDROP_PATTERN(wm));
		writel(0, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PERIOD(wm));
		writel(1, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PATTERN(wm));

		writel(1, vfe->base + VFE_BUS_WM_MMU_PREFETCH_CFG(wm));
		writel(0xFFFFFFFF, vfe->base + VFE_BUS_WM_MMU_PREFETCH_MAX_OFFSET(wm));

		/* frame based */
		writel(WM_CFG_EN, vfe->base + VFE_BUS_WM_CFG(wm));
	}
}

/* Statistics write masters are frame based and fill the output's kernel buffer */
static void vfe_output_start_stats(struct vfe_device *vfe, struct vfe_output *output)
{
	u8 wm = output->wm[0].bus_client;

	writel(0, vfe->base + VFE_BUS_WM_IMAGE_CFG_0(wm));
	writel(0, vfe->base + VFE_BUS_WM_IMAGE_CFG_1(wm));
	writel(1, vfe->base + VFE_BUS_WM_IMAGE_CFG_2(wm));
	writel(VFE_BUS_WM_PACKER_FMT_V3_PLAIN_64,
	       vfe->base + VFE_BUS_WM_PACKER_CFG(wm));

	/* no dropped frames, one irq per frame */
	writel(0, vfe->base + VFE_BUS_WM_FRAMEDROP_PERIOD(wm));
	writel(1, vfe->base + VFE_BUS_WM_FRAMEDROP_PATTERN(wm));
	writel(0, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PERIOD(wm));
	writel(1, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PATTERN(wm));

	writel(1, vfe->base + VFE_BUS_WM_MMU_PREFETCH_CFG(wm));
	writel(output->pad == MSM_VFE_PAD_SRC_AWB ? output->dma_size - 1 : U32_MAX,
	       vfe->base + VFE_BUS_WM_MMU_PREFETCH_MAX_OFFSET(wm));

	writel(WM_CFG_EN | WM_CFG_MODE, vfe->base + VFE_BUS_WM_CFG(wm));
}

/* An RDI output has one line based write master dumping the CSI-2 payload */
static void vfe_output_start_rdi(struct vfe_device *vfe, struct vfe_output *output)
{
	struct v4l2_pix_format_mplane *pix = &output->video_out.active_fmt.fmt.pix_mp;
	u32 pitch = pix->plane_fmt[0].bytesperline;
	u32 packed_width = ALIGN(pix->width * 5 / 4, 16);
	bool padded = output->video_out.rdi860_padded_raw10 &&
		      camss_rdi860_packed_raw10(pix->pixelformat) &&
		      !(pix->width % 4) && pitch > packed_width;
	u8 wm = output->wm[0].bus_client;

	if (padded) {
		/* Fitted pass-through RAW10 width is counted in 128-bit words. */
		writel(pitch * pix->height, vfe->base + VFE_BUS_WM_FRAME_INCR(wm));
		writel(pix->height << 16 | packed_width / 16,
		       vfe->base + VFE_BUS_WM_IMAGE_CFG_0(wm));
		writel(0, vfe->base + VFE_BUS_WM_IMAGE_CFG_1(wm));
		writel(pitch, vfe->base + VFE_BUS_WM_IMAGE_CFG_2(wm));
	} else {
		writel(ALIGN(pitch, 16) * pix->height >> 8,
		       vfe->base + VFE_BUS_WM_FRAME_INCR(wm));

		writel((WM_IMAGE_CFG_0_DEFAULT_WIDTH & 0xFFFF),
		       vfe->base + VFE_BUS_WM_IMAGE_CFG_0(wm));
		writel(WM_IMAGE_CFG_2_DEFAULT_STRIDE,
		       vfe->base + VFE_BUS_WM_IMAGE_CFG_2(wm));
	}
	writel(0, vfe->base + VFE_BUS_WM_PACKER_CFG(wm));

	/* no dropped frames, one irq per frame */
	/* Lite860 has no frame-drop registers in its OEM bus table. */
	if (!IS_VFE_860_LITE(vfe)) {
		writel(0, vfe->base + VFE_BUS_WM_FRAMEDROP_PERIOD(wm));
		writel(1, vfe->base + VFE_BUS_WM_FRAMEDROP_PATTERN(wm));
	}
	writel(0, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PERIOD(wm));
	writel(1, vfe->base + VFE_BUS_WM_IRQ_SUBSAMPLE_PATTERN(wm));

	writel(1, vfe->base + VFE_BUS_WM_MMU_PREFETCH_CFG(wm));
	writel(0xFFFFFFFF, vfe->base + VFE_BUS_WM_MMU_PREFETCH_MAX_OFFSET(wm));

	writel(WM_CFG_EN | (padded ? 0 : WM_CFG_MODE), vfe->base + VFE_BUS_WM_CFG(wm));
}

bool vfe_780_awb_matches(struct vfe_device *vfe, struct vfe_output *output,
			 dma_addr_t addr)
{
	return readl(vfe->base + VFE_BUS_WM_ADDR_STATUS_0(output->wm[0].bus_client)) ==
	       lower_32_bits(addr >> 8);
}

static void vfe_output_start(struct vfe_device *vfe, struct vfe_output *output)
{
	/* no clock gating at bus input */
	writel(WM_CGC_OVERRIDE_ALL, vfe->base + VFE_BUS_WM_CGC_OVERRIDE);

	writel(0x0, vfe->base + VFE_BUS_WM_TEST_BUS_CTRL);

	if (output->pad == MSM_VFE_PAD_SRC_AWB) {
		vfe_output_start_stats(vfe, output);
		vfe_880_awb_enable(vfe, true);
	} else if (output->pad == MSM_VFE_PAD_SRC_STATS) {
		vfe_output_start_stats(vfe, output);
	} else if (output->line->is_pix) {
		vfe_output_start_pix(vfe, output);
	} else {
		vfe_output_start_rdi(vfe, output);
	}
}

static void vfe_output_stop(struct vfe_device *vfe, struct vfe_output *output)
{
	bool ubwc = vfe_780_output_is_ubwc(output);
	unsigned int i;

	if (output->pad == MSM_VFE_PAD_SRC_AWB)
		vfe_880_awb_enable(vfe, false);

	for (i = 0; i < output->wm_num; i++) {
		u8 wm = output->wm[i].bus_client;

		writel(0, vfe->base + VFE_BUS_WM_CFG(wm));
		if (ubwc) {
			writel(0, vfe->base + VFE_BUS_WM_UBWC_MODE_CFG(wm));
			writel(0, vfe->base + VFE_BUS_WM_FRAME_INCR(wm));
		}
	}
}

static void vfe_output_update(struct vfe_device *vfe, struct vfe_output *output,
			      struct camss_buffer *buf)
{
	bool ubwc = vfe_780_output_is_ubwc(output);
	unsigned int i;

	for (i = 0; i < output->wm_num; i++) {
		u8 wm = output->wm[i].bus_client;
		dma_addr_t addr;

		/*
		 * Each frame consumes one programmed address. Statistics land
		 * in the output's kernel buffer, handed over once per queued
		 * buffer; camss-video sets addr[1] = addr[0] + bytesperline *
		 * height for NV12.
		 */
		if (output->pad == MSM_VFE_PAD_SRC_AWB) {
			size_t offset = output->awb_next * output->dma_size;

			output->awb_next ^= 1;
			addr = output->dma_addr + offset;
			buf->addr[0] = addr;

			/* Detect short hardware writes instead of reusing old cells. */
			memset(output->dma_vaddr + offset, 0, output->dma_size);
			dma_wmb();
		} else if (output->pad == MSM_VFE_PAD_SRC_STATS) {
			addr = lower_32_bits(output->dma_addr);
		} else if (ubwc) {
			const struct camss_ife860_ubwc_plane *layout =
				&output->video_out.ubwc.plane[output->wm[i].plane];
			dma_addr_t base = buf->addr[0];

			writel(lower_32_bits((base + layout->meta_offset) >> 8),
			       vfe->base + VFE_BUS_WM_UBWC_META_ADDR(wm));
			addr = base + layout->data_offset;
		} else {
			addr = lower_32_bits(buf->addr[output->wm[i].plane]);
		}

		writel(lower_32_bits(addr >> 8), vfe->base + VFE_BUS_WM_IMAGE_ADDR(wm));

		dev_dbg(vfe->camss->dev, "wm:%d, image buf addr:%pad\n", wm, &addr);
	}
}

/* The PIX line is latched through the CSID's IPP path, RDIs through their own */
static int vfe_reg_update_port(struct vfe_device *vfe, enum vfe_line_id line_id)
{
	return vfe->line[line_id].is_pix ? CSID_780_CUSTOM_PORT_ID_IPP0 : line_id;
}

static void vfe_reg_update(struct vfe_device *vfe, enum vfe_line_id line_id)
{
	camss_reg_update(vfe->camss, vfe->id, vfe_reg_update_port(vfe, line_id), false);
}

static inline void vfe_reg_update_clear(struct vfe_device *vfe,
					enum vfe_line_id line_id)
{
	camss_reg_update(vfe->camss, vfe->id, vfe_reg_update_port(vfe, line_id), true);
}

static int vfe_780_awb_build_grid(struct vfe_line *line, struct vfe_awb_grid *grid)
{
	const struct v4l2_mbus_framefmt *sink = &line->fmt[MSM_VFE_PAD_SINK];

	if (!vfe_780_uses_nv12_pipe(line))
		return -EINVAL;

	return vfe_880_awb_build_grid(grid, sink->width, sink->height);
}

int vfe_780_awb_prepare(struct vfe_line *line, struct vfe_output *awb)
{
	int ret;

	ret = vfe_780_awb_build_grid(line, &awb->awb_grid);
	if (ret)
		return ret;

	vfe_880_awb_prepare(to_vfe(line), &awb->awb_grid);
	return 0;
}

static bool vfe_780_is_fitted_uke(struct device *dev)
{
	return of_device_is_compatible(dev->of_node, "qcom,sm7675-camss") &&
	       of_machine_is_compatible("xiaomi,uke");
}

/* Set up all pixel input before the write masters and their IPP update. */
static int vfe_line_prepare(struct vfe_line *line)
{
	struct v4l2_pix_format_mplane *pix = &line->output[0].video_out.active_fmt.fmt.pix_mp;
	struct vfe_device *vfe = to_vfe(line);
	struct vfe_output *awb = &line->output[MSM_VFE_PAD_NUM_PIX - 1];
	bool awb_streaming = line->num_pads > MSM_VFE_PAD_SRC_AWB &&
			     READ_ONCE(awb->awb_streaming);
	int ret;

	if (awb_streaming) {
		ret = vfe_780_awb_build_grid(line, &awb->awb_grid);
		if (ret)
			return ret;
	} else {
		awb->awb_grid.tile_width = 0;
	}

	if (line->is_pix && vfe_780_is_fitted_uke(vfe->camss->dev))
		vfe_880_set_black_level(vfe, NULL);

	if (vfe_780_uses_nv12_pipe(line))
		vfe_880_setup_pixel_pipe(vfe, line, pix->width, pix->height,
					 pix->pixelformat == V4L2_PIX_FMT_QC10C);

	if (awb_streaming)
		vfe_880_awb_prepare(vfe, &awb->awb_grid);

	return 0;
}

static const struct camss_video_ops vfe_video_ops_780 = {
	.queue_buffer = vfe_queue_buffer_v2,
	.start_metadata = vfe_start_metadata,
	.flush_buffers = vfe_flush_buffers,
	.prepare_buffer = vfe_params_prepare,
};

/* Blocks the IFE does not implement, the OPE's among them */
static int vfe_params_block_unsupported(struct device *dev,
					const struct v4l2_isp_block_header *block)
{
	dev_dbg(dev, "Unsupported parameters block type %u\n", block->type);

	return -EINVAL;
}

static int vfe_params_wb_gain_validate(struct device *dev,
				       const struct v4l2_isp_block_header *block)
{
	const struct camss_params_wb_gain *wb;
	bool fitted = block->flags & CAMSS_WB_GAIN_FL_FITTED;

	if (fitted) {
		if (!vfe_780_is_fitted_uke(dev))
			return -EOPNOTSUPP;
		if (block->flags != (CAMSS_WB_GAIN_FL_FITTED | V4L2_ISP_PARAMS_FL_BLOCK_ENABLE) ||
		    block->size != sizeof(*wb))
			return -EINVAL;
	} else if (block->flags && block->flags != V4L2_ISP_PARAMS_FL_BLOCK_ENABLE &&
		   block->flags != V4L2_ISP_PARAMS_FL_BLOCK_DISABLE) {
		return -EINVAL;
	}

	if (block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return 0;

	wb = container_of(block, struct camss_params_wb_gain, header);
	if (fitted && (!wb->g_gain || !wb->b_gain || !wb->r_gain))
		return -EINVAL;
	if ((wb->g_gain | wb->b_gain | wb->r_gain) & BIT(15) ||
	    wb->g_sub || wb->b_sub || wb->r_sub ||
	    wb->g_add || wb->b_add || wb->r_add ||
	    wb->_pad[0] || wb->_pad[1] || wb->_pad[2]) {
		dev_dbg(dev, "Invalid IFE white balance gains or offsets\n");
		return -EINVAL;
	}

	return 0;
}

static int vfe_params_color_correct_validate(struct device *dev,
					    const struct v4l2_isp_block_header *block)
{
	const struct camss_params_color_correct *cc;
	unsigned int i;

	if (block->flags & ~(V4L2_ISP_PARAMS_FL_BLOCK_ENABLE |
			     V4L2_ISP_PARAMS_FL_BLOCK_DISABLE))
		return -EINVAL;
	if (block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return 0;

	cc = container_of(block, struct camss_params_color_correct, header);
	if (cc->qfactor > 3)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(cc->a); i++) {
		if ((cc->a[i] | cc->b[i] | cc->c[i]) & ~GENMASK(11, 0) ||
		    cc->k[i] || cc->_pad[i]) {
			dev_dbg(dev, "Invalid IFE color correction coefficients or offsets\n");
			return -EINVAL;
		}
	}

	return 0;
}

static int vfe_params_aec_bhist_validate(struct device *dev,
					 const struct v4l2_isp_block_header *block)
{
	const struct camss_params_aec_bhist *bhist;

	if (block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return 0;

	bhist = container_of(block, struct camss_params_aec_bhist, header);

	if ((bhist->left | bhist->top | bhist->width | bhist->height) & 1 ||
	    bhist->width < 2 || bhist->height < 2) {
		dev_dbg(dev, "Invalid AEC BHIST region %ux%u@%u,%u\n",
			bhist->width, bhist->height, bhist->left, bhist->top);
		return -EINVAL;
	}

	return 0;
}

static int vfe_params_ife_demosaic_validate(struct device *dev,
					    const struct v4l2_isp_block_header *block)
{
	const struct camss_params_ife_demosaic *cfg;

	if (!vfe_780_is_fitted_uke(dev))
		return -EOPNOTSUPP;

	if (block->flags & ~(V4L2_ISP_PARAMS_FL_BLOCK_ENABLE |
			     V4L2_ISP_PARAMS_FL_BLOCK_DISABLE))
		return -EINVAL;

	if (block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return block->flags == V4L2_ISP_PARAMS_FL_BLOCK_DISABLE &&
		       block->size == sizeof(*block) ? 0 : -EINVAL;

	if (block->size != sizeof(*cfg))
		return -EINVAL;

	cfg = container_of(block, struct camss_params_ife_demosaic, header);
	if (cfg->classifier_a > CAMSS_IFE_DEMOSAIC_CLASSIFIER_A_MAX ||
	    cfg->dynamic_green_clamp > 1 ||
	    memchr_inv(cfg->_pad, 0, sizeof(cfg->_pad)))
		return -EINVAL;

	return 0;
}

static int vfe_params_ife_black_level_validate(struct device *dev,
					       const struct v4l2_isp_block_header *block)
{
	const struct camss_params_ife_black_level *cfg;

	if (!vfe_780_is_fitted_uke(dev))
		return -EOPNOTSUPP;

	if (block->flags & ~(V4L2_ISP_PARAMS_FL_BLOCK_ENABLE |
			     V4L2_ISP_PARAMS_FL_BLOCK_DISABLE))
		return -EINVAL;

	if (block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return block->flags == V4L2_ISP_PARAMS_FL_BLOCK_DISABLE &&
		       block->size == sizeof(*block) ? 0 : -EINVAL;

	if (block->size != sizeof(*cfg))
		return -EINVAL;

	cfg = container_of(block, struct camss_params_ife_black_level, header);
	if (cfg->black_level > CAMSS_IFE860_BLACK_LEVEL_MAX || cfg->_pad)
		return -EINVAL;

	return 0;
}

static int vfe_params_ife_crop_validate(struct device *dev,
				       const struct v4l2_isp_block_header *block)
{
	const struct camss_params_ife_crop_position *cfg;

	if (!vfe_780_is_fitted_uke(dev))
		return -EOPNOTSUPP;

	if (block->flags == V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
		return block->size == sizeof(*block) ? 0 : -EINVAL;
	if (block->flags & ~V4L2_ISP_PARAMS_FL_BLOCK_ENABLE ||
	    block->size != sizeof(*cfg))
		return -EINVAL;

	cfg = container_of(block, struct camss_params_ife_crop_position, header);
	if (!cfg->width || !cfg->height ||
	    ((cfg->left | cfg->top | cfg->width | cfg->height) & 1))
		return -EINVAL;

	return 0;
}

/*
 * Every type up to the last one the IFE accepts has an entry, so that no
 * block passes validation with a size of zero.
 */
static const struct v4l2_isp_params_block_type_info vfe_params_info[] = {
	[0] = {
		.size = sizeof(struct v4l2_isp_params_block_header),
		.block_validate = vfe_params_block_unsupported,
	},
	[CAMSS_PARAMS_WB_GAIN] = {
		.size = sizeof(struct camss_params_wb_gain),
		.block_validate = vfe_params_wb_gain_validate,
	},
	[CAMSS_PARAMS_CHROMA_ENHAN] = {
		.size = sizeof(struct camss_params_chroma_enhan),
		.block_validate = vfe_params_block_unsupported,
	},
	[CAMSS_PARAMS_COLOR_CORRECT] = {
		.size = sizeof(struct camss_params_color_correct),
		.block_validate = vfe_params_color_correct_validate,
	},
	[CAMSS_PARAMS_GAMMA] = {
		.size = sizeof(struct camss_params_gamma),
		.block_validate = vfe_params_block_unsupported,
	},
	[CAMSS_PARAMS_AEC_BHIST] = {
		.size = sizeof(struct camss_params_aec_bhist),
		.block_validate = vfe_params_aec_bhist_validate,
	},
	[CAMSS_PARAMS_IFE_DEMOSAIC] = {
		.size = sizeof(struct camss_params_ife_demosaic),
		.block_validate = vfe_params_ife_demosaic_validate,
	},
	[CAMSS_PARAMS_IFE_BLACK_LEVEL] = {
		.size = sizeof(struct camss_params_ife_black_level),
		.block_validate = vfe_params_ife_black_level_validate,
	},
	[CAMSS_PARAMS_IFE_CROP_POSITION] = {
		.size = sizeof(struct camss_params_ife_crop_position),
		.block_validate = vfe_params_ife_crop_validate,
	},
};

/* Clip the region to the Bayer frame entering the line, then count quads */
static void vfe_params_aec_bhist(struct vfe_device *vfe, struct vfe_line *line,
				 const struct camss_params_aec_bhist *bhist)
{
	u32 frame_w = line->fmt[MSM_VFE_PAD_SINK].width & ~1u;
	u32 frame_h = line->fmt[MSM_VFE_PAD_SINK].height & ~1u;
	u32 left, top, width, height;

	if (frame_w < 2 || frame_h < 2)
		return;

	left = min_t(u32, bhist->left, frame_w - 2);
	top = min_t(u32, bhist->top, frame_h - 2);
	width = min_t(u32, bhist->width, frame_w - left);
	height = min_t(u32, bhist->height, frame_h - top);

	vfe_880_set_aec_bhist_region(vfe, left / 2, top / 2,
				     width / 2 - 1, height / 2 - 1);
}

/* Resolve from the immutable startup gains, never from the last frame. */
static int vfe_params_fitted_wb(const struct vfe_line *line,
				const struct camss_params_wb_gain *trim,
				struct camss_params_wb_gain *wb)
{
	const struct vfe_fitted_wb *base = &line->fitted_wb;
	u32 r, g, b, divisor;

	if (!vfe_780_uses_nv12_pipe(line))
		return -EOPNOTSUPP;
	if (!base->red || !base->green || !base->blue)
		return -ENODATA;

	/* Products are Q20. Normalize once before rounding back to Q10. */
	r = (u32)base->red * trim->r_gain;
	g = (u32)base->green * trim->g_gain;
	b = (u32)base->blue * trim->b_gain;
	divisor = max(max3(r, g, b), 1U << 20);
	wb->r_gain = DIV_ROUND_CLOSEST_ULL((u64)r << 10, divisor);
	wb->g_gain = DIV_ROUND_CLOSEST_ULL((u64)g << 10, divisor);
	wb->b_gain = DIV_ROUND_CLOSEST_ULL((u64)b << 10, divisor);

	return wb->r_gain && wb->g_gain && wb->b_gain ? 0 : -ERANGE;
}

/* Resolve all stream-dependent blocks before writing any parameters. */
static int vfe_params_resolve(const struct vfe_line *line,
			      const struct v4l2_isp_buffer *params,
			      struct v4l2_rect *position,
			      struct camss_params_wb_gain *fitted)
{
	const struct v4l2_rect *base = &line->active_pixel_crop;
	const struct v4l2_rect *bounds = &line->active_pixel_bounds;
	bool saw_wb = false;
	size_t offset = 0;

	while (offset < params->data_size) {
		const struct v4l2_isp_block_header *block =
			(const struct v4l2_isp_block_header *)&params->data[offset];
		const struct camss_params_ife_crop_position *cfg;

		offset += block->size;
		if (block->type == CAMSS_PARAMS_WB_GAIN) {
			bool relative = block->flags & CAMSS_WB_GAIN_FL_FITTED;

			if (saw_wb && (relative || fitted->g_gain))
				return -EINVAL;
			saw_wb = true;
			if (relative) {
				const struct camss_params_wb_gain *trim;
				int ret;

				trim = container_of(block, struct camss_params_wb_gain, header);
				ret = vfe_params_fitted_wb(line, trim, fitted);
				if (ret)
					return ret;
			}
			continue;
		}
		if (block->type != CAMSS_PARAMS_IFE_CROP_POSITION)
			continue;
		if (position->width)
			return -EINVAL;
		if (!line->is_pix || !base->width || !base->height ||
		    base->width > bounds->width || base->height > bounds->height ||
		    line->output[0].video_out.active_fmt.fmt.pix_mp.pixelformat !=
		    V4L2_PIX_FMT_NV12)
			return -EOPNOTSUPP;

		*position = *base;
		if (block->flags == V4L2_ISP_PARAMS_FL_BLOCK_DISABLE)
			continue;

		cfg = container_of(block, struct camss_params_ife_crop_position, header);
		if (cfg->width != base->width || cfg->height != base->height ||
		    cfg->left > bounds->width - base->width ||
		    cfg->top > bounds->height - base->height)
			return -ERANGE;

		position->left = cfg->left;
		position->top = cfg->top;
	}

	return 0;
}

static int vfe_params_apply(struct vfe_device *vfe, struct vfe_line *line,
			    const struct v4l2_isp_buffer *params)
{
	struct camss_params_wb_gain fitted = {};
	struct v4l2_rect position = {};
	size_t offset = 0;
	int ret;

	ret = vfe_params_resolve(line, params, &position, &fitted);
	if (ret)
		return ret;

	/* validated at prepare: every block fits and has a non-zero size */
	while (offset < params->data_size) {
		const struct v4l2_isp_block_header *block =
			(const struct v4l2_isp_block_header *)&params->data[offset];
		bool disable = block->flags & V4L2_ISP_PARAMS_FL_BLOCK_DISABLE;
		const struct camss_params_aec_bhist *bhist;
		const struct camss_params_ife_black_level *black_level;
		const struct camss_params_ife_demosaic *demosaic;
		const struct camss_params_color_correct *cc;
		const struct camss_params_wb_gain *wb;

		switch (block->type) {
		case CAMSS_PARAMS_WB_GAIN:
			wb = container_of(block, struct camss_params_wb_gain, header);
			if (block->flags & CAMSS_WB_GAIN_FL_FITTED)
				wb = &fitted;
			vfe_880_set_wb_gain(vfe, disable ? NULL : wb);
			break;
		case CAMSS_PARAMS_COLOR_CORRECT:
			cc = container_of(block, struct camss_params_color_correct, header);
			vfe_880_set_color_correction(vfe, disable ? NULL : cc);
			break;
		case CAMSS_PARAMS_AEC_BHIST:
			if (disable)
				break;

			bhist = container_of(block, struct camss_params_aec_bhist, header);
			vfe_params_aec_bhist(vfe, line, bhist);
			break;
		case CAMSS_PARAMS_IFE_DEMOSAIC:
			if (!vfe_780_uses_nv12_pipe(line))
				break;

			demosaic = container_of(block, struct camss_params_ife_demosaic,
						header);
			vfe_880_set_demosaic_edges(vfe, disable ? NULL : demosaic);
			break;
		case CAMSS_PARAMS_IFE_BLACK_LEVEL:
			if (!vfe_780_uses_nv12_pipe(line))
				break;

			black_level = container_of(block, struct camss_params_ife_black_level,
						   header);
			vfe_880_set_black_level(vfe, disable ? NULL : black_level);
			break;
		}

		offset += block->size;
	}

	if (position.width)
		vfe_880_set_crop_position(vfe, &position);

	return 0;
}

static void vfe_subdev_init(struct device *dev, struct vfe_device *vfe)
{
	struct vfe_line *pix = &vfe->line[VFE_LINE_PIX];

	vfe->video_ops = vfe_video_ops_780;

	/* RDI lite */
	if (vfe_is_lite(vfe)) {
		vfe_add_rdi(&vfe->line[VFE_LINE_RDI0].output[0], VFE_LITE_WM_RDI0, VFE_V3_COMP_GRP_1);
		vfe_add_rdi(&vfe->line[VFE_LINE_RDI1].output[0], VFE_LITE_WM_RDI1, VFE_V3_COMP_GRP_2);
		vfe_add_rdi(&vfe->line[VFE_LINE_RDI2].output[0], VFE_LITE_WM_RDI2, VFE_V3_COMP_GRP_3);
		vfe_add_rdi(&pix->output[0], VFE_LITE_WM_RDI3, VFE_V3_COMP_GRP_4);
		return;
	}

	/* RDI */
	vfe_add_rdi(&vfe->line[VFE_LINE_RDI0].output[0], VFE_WM_RDI0, VFE_V3_COMP_GRP_14);
	vfe_add_rdi(&vfe->line[VFE_LINE_RDI1].output[0], VFE_WM_RDI1, VFE_V3_COMP_GRP_15);
	vfe_add_rdi(&vfe->line[VFE_LINE_RDI2].output[0], VFE_WM_RDI2, VFE_V3_COMP_GRP_16);

	/* Add YUV, DS4, DS16, stats and params descriptors */
	vfe_add_yuv(&pix->output[0], VFE_WM_VIDEO_FULL_Y, VFE_WM_VIDEO_FULL_C, VFE_V3_COMP_GRP_0);
	pix->output[0].video_out.ife860_ubwc = vfe_780_is_fitted_uke(dev);
	vfe_add_ds(&pix->output[1], MSM_VFE_PAD_SRC_DS4, VFE_WM_VIDEO_DS_4, VFE_V3_COMP_GRP_0);
	vfe_add_ds(&pix->output[2], MSM_VFE_PAD_SRC_DS16, VFE_WM_VIDEO_DS_16, VFE_V3_COMP_GRP_0);
	vfe_add_stats(&pix->output[3], MSM_VFE_PAD_SRC_STATS, VFE_WM_STATS_AEC_BHIST,
		      VFE_V3_COMP_GRP_4);
	if (vfe_alloc_stats(vfe, &pix->output[3]))
		pix->output[3].wm_num = 0;	/* no statistics without their buffer */
	vfe_add_params(&pix->output[4], VFE_V3_COMP_GRP_0);

	/* PIX mode */
	vfe_set_pix(pix, 5);

	if (vfe->camss->res->version == CAMSS_7675 &&
	    of_machine_is_compatible("xiaomi,uke")) {
		struct vfe_output *awb = &pix->output[pix->num_outputs];

		vfe_add_stats(awb, MSM_VFE_PAD_SRC_AWB, VFE_WM_STATS_AWB_BG,
			      VFE_V3_COMP_GRP_6);
		if (!vfe_alloc_stats(vfe, awb)) {
			pix->num_outputs++;
			pix->num_pads++;
		}
	}
}

static void vfe_global_reset(struct vfe_device *vfe)
{
	vfe_isr_reset_ack(vfe);
}

static irqreturn_t vfe_isr(int irq, void *dev)
{
	/* nop */
	return IRQ_HANDLED;
}

static int vfe_halt(struct vfe_device *vfe)
{
	/* rely on vfe_disable_output() to stop the VFE */
	return 0;
}

const struct vfe_hw_ops vfe_ops_780 = {
	.global_reset = vfe_global_reset,
	.hw_version = vfe_hw_version,
	.isr = vfe_isr,
	.pm_domain_off = vfe_pm_domain_off,
	.pm_domain_on = vfe_pm_domain_on,
	.reg_update = vfe_reg_update,
	.reg_update_clear = vfe_reg_update_clear,
	.subdev_init = vfe_subdev_init,
	.vfe_disable = vfe_disable,
	.vfe_enable = vfe_enable_v2,
	.vfe_line_prepare = vfe_line_prepare,
	.params_info = vfe_params_info,
	.params_num_types = ARRAY_SIZE(vfe_params_info),
	.vfe_params_apply = vfe_params_apply,
	.vfe_halt = vfe_halt,
	.vfe_buf_done = vfe_buf_done,
	.vfe_output_start = vfe_output_start,
	.vfe_output_stop = vfe_output_stop,
	.vfe_output_update = vfe_output_update,
};
