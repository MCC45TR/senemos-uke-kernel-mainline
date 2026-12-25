// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual DMA admission and writer setup in private memory. */
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;
struct scatterlist { u64 dma; unsigned int len; };
struct sg_table { struct scatterlist *sgl; unsigned int nents; };
struct vb2_buffer {
	struct sg_table *sgt;
	struct { u32 data_offset, size; } planes[1];
};
struct v4l2_plane_pix_format { u32 bytesperline, sizeimage; };
struct v4l2_pix_format_mplane {
	u32 width, height, pixelformat, num_planes;
	struct v4l2_plane_pix_format plane_fmt[1];
};
struct camss_buffer { u64 addr[1]; };
#define sg_dma_address(s) ((s)->dma)
#define sg_dma_len(s) ((s)->len)
#define vb2_plane_size(v, i) ((v)->planes[i].size)
#define vb2_dma_sg_plane_desc(v, i) ((v)->sgt)
#define for_each_sgtable_dma_sg(t, sg, i) \
	for ((i) = 0, (sg) = (t)->sgl; (i) < (t)->nents; ++(i), ++(sg))
#define min_t(type, x, y) ((type)(x) < (type)(y) ? (type)(x) : (type)(y))
#define BIT_ULL(n) (1ULL << (n))
#define ALIGN(v, n) (((v) + (n) - 1) & ~((n) - 1))
#define IS_ALIGNED(v, n) (((v) & ((n) - 1)) == 0)
struct vfe_device { u32 base[12]; bool lite; };
struct vfe_output {
	struct {
		struct { struct { struct v4l2_pix_format_mplane pix_mp; } fmt; } active_fmt;
		bool rdi860_padded_raw10;
	} video_out;
	struct { u8 bus_client; } wm[1];
};
enum { V4L2_PIX_FMT_SBGGR10P = 1, V4L2_PIX_FMT_SGBRG10P,
	V4L2_PIX_FMT_SGRBG10P, V4L2_PIX_FMT_SRGGB10P };
#define IS_VFE_860_LITE(vfe) ((vfe)->lite)
#define writel(v, p) (*(p) = (v))
/* Array indices only. No MMIO or board addresses. */
#define VFE_BUS_WM_FRAME_INCR(n) ((n) + 0)
#define VFE_BUS_WM_IMAGE_CFG_0(n) ((n) + 1)
#define VFE_BUS_WM_IMAGE_CFG_1(n) ((n) + 2)
#define VFE_BUS_WM_IMAGE_CFG_2(n) ((n) + 3)
#define VFE_BUS_WM_PACKER_CFG(n) ((n) + 4)
#define VFE_BUS_WM_FRAMEDROP_PERIOD(n) ((n) + 5)
#define VFE_BUS_WM_FRAMEDROP_PATTERN(n) ((n) + 6)
#define VFE_BUS_WM_IRQ_SUBSAMPLE_PERIOD(n) ((n) + 7)
#define VFE_BUS_WM_IRQ_SUBSAMPLE_PATTERN(n) ((n) + 8)
#define VFE_BUS_WM_MMU_PREFETCH_CFG(n) ((n) + 9)
#define VFE_BUS_WM_MMU_PREFETCH_MAX_OFFSET(n) ((n) + 10)
#define VFE_BUS_WM_CFG(n) ((n) + 11)
#define WM_CFG_EN 1
#define WM_CFG_MODE 65536
#define WM_IMAGE_CFG_0_DEFAULT_WIDTH 65535
#define WM_IMAGE_CFG_2_DEFAULT_STRIDE 65535
#include "rdi.inc"

static void exercise(u32 width, u32 height, u32 pitch, u32 format)
{
	struct vfe_device vfe = { 0 };
	struct vfe_output out = { .video_out.rdi860_padded_raw10 = true };
	struct v4l2_pix_format_mplane *pix = &out.video_out.active_fmt.fmt.pix_mp;
	const u32 bytes = pitch * height;
	const u64 start = BIT_ULL(32) - ALIGN(bytes, 4096);
	struct scatterlist sg[] = { { start, 4096 }, { start + 4096, bytes - 4096 } };
	struct sg_table table = { sg, 2 };
	struct vb2_buffer vb = { .sgt = &table, .planes = {{ 0, bytes }} };
	struct camss_buffer buf = { 0 };

	*pix = (struct v4l2_pix_format_mplane){ width, height, format, 1, {{ pitch, bytes }} };
	assert(!camss_rdi860_prepare(&vb, pix, &buf) && buf.addr[0] == start);
	vfe_output_start_rdi(&vfe, &out);
	assert(vfe.base[0] == bytes / 256 && vfe.base[11] == WM_CFG_EN);
	assert(vfe.base[1] == ((height << 16) | ((width * 5 + 63) / 64)));
	assert(vfe.base[3] == pitch);
	out.video_out.rdi860_padded_raw10 = false;
	vfe_output_start_rdi(&vfe, &out);
	assert(vfe.base[11] == (WM_CFG_EN | WM_CFG_MODE));
	out.video_out.rdi860_padded_raw10 = true;
	pix->pixelformat = 0;
	vfe_output_start_rdi(&vfe, &out);
	assert(vfe.base[11] == (WM_CFG_EN | WM_CFG_MODE));
	pix->pixelformat = format;

#define REJECT(change, restore) do { \
		buf.addr[0] = 42; change; \
		assert(camss_rdi860_prepare(&vb, pix, &buf) == -EINVAL && buf.addr[0] == 42); \
		restore; \
	} while (0)
	REJECT(vb.sgt = NULL, vb.sgt = &table);
	REJECT(table.nents = 0, table.nents = 2);
	REJECT(table.sgl = NULL, table.sgl = sg);
	REJECT(sg[1].len--, sg[1].len++);
	REJECT(sg[1].dma++, sg[1].dma--);
	REJECT(sg[1].dma--, sg[1].dma++);
	REJECT(vb.planes[0].size--, vb.planes[0].size++);
	REJECT(vb.planes[0].data_offset = 1, vb.planes[0].data_offset = 0);
	REJECT(pix->width--, pix->width++);
	REJECT(pix->height = 0, pix->height = height);
	REJECT(pix->plane_fmt[0].sizeimage--, pix->plane_fmt[0].sizeimage++);
	REJECT(pix->num_planes = 2, pix->num_planes = 1);
	table.nents = 1;
	sg[0].len = bytes;
	REJECT(sg[0].dma++, sg[0].dma--);
	REJECT(sg[0].dma += 4096, sg[0].dma -= 4096);
	sg[0].dma = 0x100000;
	assert(!camss_rdi860_prepare(&vb, pix, &buf) && buf.addr[0] == sg[0].dma);
}

int main(void)
{
	for (unsigned int format = 1; format <= 4; ++format) {
		exercise(3280, 2460, 4112, format);
		exercise(3280, 2460, 4160, format);
		exercise(4208, 3120, 5264, format);
		exercise(4208, 3120, 5376, format);
	}
	puts("PASS RDI860 native/padded, 16 layouts, 224 refusals, remap and fallback");
	return 0;
}
