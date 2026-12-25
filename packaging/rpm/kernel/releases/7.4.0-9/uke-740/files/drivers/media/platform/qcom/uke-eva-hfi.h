/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_EVA_HFI_H
#define UKE_EVA_HFI_H

#ifdef __KERNEL__
#include <linux/compiler.h>
#include <linux/dma-mapping.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/types.h>
typedef u8 uke_eva_u8;
typedef u32 uke_eva_u32;
typedef u64 uke_eva_u64;
#else
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t uke_eva_u8;
typedef uint32_t uke_eva_u32;
typedef uint64_t uke_eva_u64;
#endif

/* Cliffs host and CDSP tables have the same descriptor layout. The host
 * allocation also contains the SFR and QDSS regions. These are wire sizes.
 */
#define UKE_EVA_QUEUE_COUNT 3
#define UKE_EVA_TABLE_HEADER_BYTES 288
#define UKE_EVA_QUEUE_HEADER_BYTES 56
#define UKE_EVA_TABLE_BYTES (UKE_EVA_TABLE_HEADER_BYTES + UKE_EVA_QUEUE_COUNT * UKE_EVA_QUEUE_HEADER_BYTES)
#define UKE_EVA_QUEUE_BYTES 819200
#define UKE_EVA_HOST_BYTES (4 * 1024 * 1024)
#define UKE_EVA_CDSP_BYTES (3 * 1024 * 1024)
#define UKE_EVA_SFR_BYTES (1024 * 1024)
#define UKE_EVA_SFR_OFFSET (UKE_EVA_HOST_BYTES - UKE_EVA_SFR_BYTES)
#define UKE_EVA_MSG_MAX_BYTES (12 * 1024)
#define UKE_EVA_MSG_SYS_INIT_DONE 0x00020001
#define UKE_EVA_MSG_EVENT_NOTIFY 0x00021001
#define UKE_EVA_EVENT_SYS_ERROR 1
#define UKE_EVA_EVENT_SESSION_ERROR 2
#define UKE_EVA_ERROR_INVALID_SCALE_FACTOR 0x1012
#define UKE_EVA_ERROR_UPSCALE_NOT_SUPPORTED 0x1013
#define UKE_EVA_RX_REQUEST_OFFSET 32
#define UKE_EVA_TX_REQUEST_OFFSET 36
#define UKE_EVA_READ_INDEX_OFFSET 48
#define UKE_EVA_WRITE_INDEX_OFFSET 52
#define UKE_EVA_ARP_BYTES 0x300000
#define UKE_EVA_SESSION_COMMAND_MAX_BYTES 76
#define UKE_EVA_DME_CONFIG_BYTES 1024
#define UKE_EVA_CMD_DME_CONFIG 0x04011040
#define UKE_EVA_MSG_DME_CONFIG 0x04021030
#define UKE_EVA_COLOR_NV12 2
#define UKE_EVA_CMD_DME_FRAME 0x04011041
#define UKE_EVA_MSG_DME_FRAME 0x04021050
#define UKE_EVA_DME_FRAME_HEADER_BYTES 52
#define UKE_EVA_DME_DESCRIPTOR_BYTES 44
#define UKE_EVA_DME_BUFFER_COUNT 12
#define UKE_EVA_DME_FRAME_BYTES (UKE_EVA_DME_FRAME_HEADER_BYTES + \
				 UKE_EVA_DME_BUFFER_COUNT * UKE_EVA_DME_DESCRIPTOR_BYTES)
#define UKE_EVA_DME_SOURCE_SLOT 0
#define UKE_EVA_DME_WARPED_SLOT 1
#define UKE_EVA_DME_REFERENCE_SLOT 2
#define UKE_EVA_DME_FIRST_SOURCE_SLOT 3
#define UKE_EVA_DME_SOURCE_CONTEXT_SLOT 4
#define UKE_EVA_DME_REFERENCE_CONTEXT_SLOT 5
#define UKE_EVA_DME_FRAME_CONFIG_SLOT 9
#define UKE_EVA_DME_STATS_SLOT 10
#define UKE_EVA_DME_FRAME_CONFIG_BYTES 244
#define UKE_EVA_DME_STATS_BYTES 1024
#define UKE_EVA_DME_STATS_ALIGNMENT 4096
#define UKE_EVA_DME_CONTEXT_BYTES 0xaa00
#define UKE_EVA_CMD_DME_SET_PERSIST 0x0401104d
#define UKE_EVA_MSG_DME_SET_PERSIST 0x04021034
#define UKE_EVA_DME_PERSIST_PACKET_BYTES 176
#define UKE_EVA_DME_PERSIST_COUNT 2
#define UKE_EVA_DME_PERSIST_ALIGNMENT 4096
#define UKE_EVA_DME_PERSIST2_BASE_BYTES 0x2a000
#define UKE_EVA_IOVA_START 0x4b000000ULL
#define UKE_EVA_IOVA_END 0xdaffffffULL
#define UKE_EVA_HFI_KERNEL_FENCE_BIT (1ULL << 63)

struct uke_eva_dme_nv12_layout {
	uke_eva_u32 stride;
	uke_eva_u32 y_bytes;
	uke_eva_u32 uv_bytes;
	uke_eva_u32 total_bytes;
};

struct uke_eva_dme_buffer {
	uke_eva_u64 iova;
	uke_eva_u32 bytes;
};

struct uke_eva_dme_persist_sizes {
	uke_eva_u32 first;
	uke_eva_u32 second;
};

struct uke_eva_dme_frame {
	uke_eva_u32 session;
	uke_eva_u32 stream;
	uke_eva_u64 transaction;
	uke_eva_u64 client_tag;
	struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT];
};

enum uke_eva_hfi_session_transition {
	UKE_EVA_SESSION_OPEN,
	UKE_EVA_SESSION_START,
	UKE_EVA_SESSION_STOP,
	UKE_EVA_SESSION_END,
	UKE_EVA_SESSION_SET_ARP,
	UKE_EVA_SESSION_RELEASE_ARP,
};

struct uke_eva_hfi_session_operation {
	uke_eva_u32 command;
	uke_eva_u32 reply;
	unsigned int command_bytes;
	unsigned int minimum_reply_bytes;
};

static const struct uke_eva_hfi_session_operation uke_eva_hfi_sessions[] = {
	[UKE_EVA_SESSION_OPEN]  = { 0x00010007, 0x00020006, 32, 24 },
	[UKE_EVA_SESSION_START] = { 0x04011088, 0x04021058, 12, 44 },
	[UKE_EVA_SESSION_STOP]  = { 0x04011089, 0x04021059, 12, 44 },
	[UKE_EVA_SESSION_END]   = { 0x00010008, 0x00020007, 12, 16 },
	[UKE_EVA_SESSION_SET_ARP] = { 0x04011001, 0x04021001, UKE_EVA_SESSION_COMMAND_MAX_BYTES, 48 },
	[UKE_EVA_SESSION_RELEASE_ARP] = { 0x04011002, 0x04021002, 56, 48 },
};

static inline uke_eva_u32 uke_eva_hfi_get(const uke_eva_u8 *field)
{
	return (uke_eva_u32)field[0] | (uke_eva_u32)field[1] << 8 |
	       (uke_eva_u32)field[2] << 16 | (uke_eva_u32)field[3] << 24;
}

static inline void uke_eva_hfi_put(uke_eva_u8 *field, uke_eva_u32 value)
{
	field[0] = value;
	field[1] = value >> 8;
	field[2] = value >> 16;
	field[3] = value >> 24;
}

static inline bool uke_eva_hfi_iova_in_window(uke_eva_u64 iova, size_t bytes)
{
	return bytes && iova >= UKE_EVA_IOVA_START && iova <= UKE_EVA_IOVA_END &&
	       bytes - 1 <= UKE_EVA_IOVA_END - iova;
}

static inline int
uke_eva_dme_nv12_layout(uke_eva_u32 width, uke_eva_u32 height,
		       struct uke_eva_dme_nv12_layout *layout)
{
	const uke_eva_u64 field_max = 0xffffffffULL;
	uke_eva_u64 stride, y_rows, uv_rows, y_bytes, uv_bytes;

	if (!width || !height)
		return -EINVAL;

	stride = ((uke_eva_u64)width + 127) & ~127ULL;
	y_rows = ((uke_eva_u64)height + 31) & ~31ULL;
	uv_rows = ((((uke_eva_u64)height + 1) / 2) + 15) & ~15ULL;
	if (stride > field_max || y_rows > field_max)
		return -ERANGE;

	y_bytes = stride * y_rows;
	uv_bytes = stride * uv_rows;
	if (y_bytes > field_max || uv_bytes > field_max - y_bytes)
		return -ERANGE;

	*layout = (struct uke_eva_dme_nv12_layout) {
		.stride = stride,
		.y_bytes = y_bytes,
		.uv_bytes = uv_bytes,
		.total_bytes = y_bytes + uv_bytes,
	};
	return 0;
}

static inline void
uke_eva_hfi_dme_write_source(uke_eva_u8 *packet, uke_eva_u32 width,
			     uke_eva_u32 height,
			     const struct uke_eva_dme_nv12_layout *layout)
{
	uke_eva_u8 *planes = packet + 0x38;

	uke_eva_hfi_put(packet + 0x2c, width);
	uke_eva_hfi_put(packet + 0x30, height);
	uke_eva_hfi_put(packet + 0x34, UKE_EVA_COLOR_NV12);

	/* The wire carries four strides followed by four plane sizes. */
	memset(planes, 0, 32);
	uke_eva_hfi_put(planes + 4, layout->stride);
	uke_eva_hfi_put(planes + 12, layout->stride);
	uke_eva_hfi_put(planes + 20, layout->y_bytes);
	uke_eva_hfi_put(planes + 28, layout->uv_bytes);
}

static inline int
uke_eva_dme_nv12_source(uke_eva_u8 *packet, size_t capacity, uke_eva_u32 width,
		       uke_eva_u32 height, struct uke_eva_dme_nv12_layout *layout)
{
	int ret;

	if (!packet || !layout || !width || !height)
		return -EINVAL;
	if (capacity < UKE_EVA_DME_CONFIG_BYTES)
		return -EMSGSIZE;
	if (uke_eva_hfi_get(packet) != UKE_EVA_DME_CONFIG_BYTES ||
	    uke_eva_hfi_get(packet + 4) != UKE_EVA_CMD_DME_CONFIG)
		return -EPROTO;

	ret = uke_eva_dme_nv12_layout(width, height, layout);
	if (ret)
		return ret;
	uke_eva_hfi_dme_write_source(packet, width, height, layout);
	return 0;
}

/*
 * The fitted video client gives the unwarped, reference and warped images
 * identical linear NV12 geometry. Build its DME-only session preset.
 * The transport sets the transaction when it submits the command.
 */
static inline int
uke_eva_hfi_dme_config_packet(uke_eva_u8 *packet, size_t capacity,
			      uke_eva_u32 session, uke_eva_u32 stream,
			      uke_eva_u32 width, uke_eva_u32 height)
{
	static const uke_eva_u32 preset[] = {
		1, 26, 0xffffffe6U, 4, 12, 8, 50, 6,
	};
	struct uke_eva_dme_nv12_layout layout;
	unsigned int i;
	int ret;

	if (!packet || !session)
		return -EINVAL;
	if (capacity < UKE_EVA_DME_CONFIG_BYTES)
		return -EMSGSIZE;
	ret = uke_eva_dme_nv12_layout(width, height, &layout);
	if (ret)
		return ret;

	memset(packet, 0, UKE_EVA_DME_CONFIG_BYTES);
	uke_eva_hfi_put(packet, UKE_EVA_DME_CONFIG_BYTES);
	uke_eva_hfi_put(packet + 4, UKE_EVA_CMD_DME_CONFIG);
	uke_eva_hfi_put(packet + 8, session);
	uke_eva_hfi_put(packet + 0x28, stream);
	uke_eva_hfi_dme_write_source(packet, width, height, &layout);
	memcpy(packet + 0x58, packet + 0x38, 32);
	uke_eva_hfi_put(packet + 0x78, width);
	uke_eva_hfi_put(packet + 0x7c, height);
	uke_eva_hfi_put(packet + 0x80, UKE_EVA_COLOR_NV12);
	memcpy(packet + 0x84, packet + 0x38, 32);
	uke_eva_hfi_put(packet + 0xb4, UKE_EVA_COLOR_NV12);
	uke_eva_hfi_put(packet + 0xbc, 1); /* Alignment control disabled. */
	uke_eva_hfi_put(packet + 0xc4, 12);
	uke_eva_hfi_put(packet + 0xcc, 1); /* Feature texture enabled. */
	for (i = 0; i < sizeof(preset) / sizeof(preset[0]); i++)
		uke_eva_hfi_put(packet + 0xd0 + 4 * i, preset[i]);
	uke_eva_hfi_put(packet + 0xf0, 3); /* GCE disabled. */
	return UKE_EVA_DME_CONFIG_BYTES;
}

static inline uke_eva_u32 uke_eva_dme_persist_tiles(uke_eva_u32 length, uke_eva_u32 step)
{
	/* At most 31 tiles along one axis. The step increases in pairs of 8 pixels. */
	uke_eva_u32 minimum = (length - 1) / (31 * 8) + 1;

	if (minimum > step)
		step = (minimum + 1) & ~1U;
	if (step >= 31)
		return 0;
	return (length + 8 * step - 1) / (8 * step);
}

/*
 * Match the fitted DME-only sizing path for a linear NV12 source.
 * Persist1 uses the OEM's 1920 x 1920 sizing pass. Persist2 uses the
 * warped image dimensions from the original configuration.
 */
static inline int
uke_eva_hfi_dme_persist_sizes(const uke_eva_u8 *config, size_t bytes,
			      struct uke_eva_dme_persist_sizes *sizes)
{
	/* 1920 x 1920 UBWC Y, UV, and their separately page-aligned metadata. */
	const uke_eva_u32 preview_bytes = 3686400 + 1843200 + 16384 + 8192;
	uke_eva_u32 width, height, first, storage;
	uke_eva_u64 block_count;

	if (!config || !sizes)
		return -EINVAL;
	if (bytes < UKE_EVA_DME_CONFIG_BYTES)
		return -EMSGSIZE;
	if (uke_eva_hfi_get(config) != UKE_EVA_DME_CONFIG_BYTES ||
	    uke_eva_hfi_get(config + 4) != UKE_EVA_CMD_DME_CONFIG)
		return -EPROTO;
	if (uke_eva_hfi_get(config + 0x34) != UKE_EVA_COLOR_NV12)
		return -EOPNOTSUPP;
	if (!uke_eva_hfi_get(config + 0x2c) || !uke_eva_hfi_get(config + 0x30))
		return -EINVAL;

	width = uke_eva_hfi_get(config + 0x78);
	height = uke_eva_hfi_get(config + 0x7c);
	if (width > 0xffffffefU || height > 0xffffffefU)
		return -ERANGE;
	block_count = (uke_eva_u64)(width / 8) * (height / 8);
	if (block_count <= 512) {
		uke_eva_u64 padded_width = (width + 15) & ~15U;
		uke_eva_u64 padded_height = (height + 15) & ~15U;
		uke_eva_u64 pixels = padded_width * padded_height;

		if (pixels >= (1U << 29))
			return -ERANGE;
		storage = (pixels / 4) & ~63U;
	} else {
		uke_eva_u32 x_step = 2, y_step = 2;
		uke_eva_u32 columns, rows;

		if (block_count > 16384)
			y_step = 8;
		else if (block_count > 4096)
			y_step = 4;
		if (block_count > 8192)
			x_step = 8;
		else if (block_count > 2048)
			x_step = 4;

		columns = uke_eva_dme_persist_tiles(width, x_step);
		rows = uke_eva_dme_persist_tiles(height, y_step);
		if (!columns || !rows)
			return -ERANGE;
		storage = columns * rows * 128;
	}

	first = UKE_EVA_DME_PERSIST_ALIGNMENT;
	if (uke_eva_hfi_get(config + 0xf0))
		first += 2 * preview_bytes;

	sizes->first = first;
	sizes->second = UKE_EVA_DME_PERSIST2_BASE_BYTES + ((storage + 31 + 511) & ~511U);
	if (uke_eva_hfi_get(config + 0xcc))
		sizes->second += 256;
	return 0;
}

/*
 * The firmware needs both work buffers mapped before the command is sent.
 * DMA ownership stays with the caller through firmware stop and retirement.
 */
static inline int
uke_eva_hfi_dme_persist_packet(uke_eva_u8 *packet, size_t capacity, uke_eva_u32 session,
			      uke_eva_u32 transaction,
			      const struct uke_eva_dme_buffer buffers[UKE_EVA_DME_PERSIST_COUNT])
{
	unsigned int i;

	if (!packet || !session || !transaction || !buffers)
		return -EINVAL;
	if (capacity < UKE_EVA_DME_PERSIST_PACKET_BYTES)
		return -EMSGSIZE;
	for (i = 0; i < UKE_EVA_DME_PERSIST_COUNT; i++) {
		if (buffers[i].iova % UKE_EVA_DME_PERSIST_ALIGNMENT ||
		    !uke_eva_hfi_iova_in_window(buffers[i].iova, buffers[i].bytes))
			return -ERANGE;
	}
	if (buffers[0].iova < buffers[1].iova + buffers[1].bytes &&
	    buffers[1].iova < buffers[0].iova + buffers[0].bytes)
		return -EINVAL;

	memset(packet, 0, UKE_EVA_DME_PERSIST_PACKET_BYTES);
	uke_eva_hfi_put(packet, UKE_EVA_DME_PERSIST_PACKET_BYTES);
	uke_eva_hfi_put(packet + 4, UKE_EVA_CMD_DME_SET_PERSIST);
	uke_eva_hfi_put(packet + 8, session);
	uke_eva_hfi_put(packet + 12, transaction);
	for (i = 0; i < UKE_EVA_DME_PERSIST_COUNT; i++) {
		/* The fitted command has one trailing empty descriptor. */
		uke_eva_u8 *descriptor = packet + (i + 1) * UKE_EVA_DME_DESCRIPTOR_BYTES;

		uke_eva_hfi_put(descriptor, buffers[i].iova);
		uke_eva_hfi_put(descriptor + 4, buffers[i].bytes);
	}
	return UKE_EVA_DME_PERSIST_PACKET_BYTES;
}

/*
 * The fitted client supplies a separate, little-endian frame preset in slot 9.
 * The floating-point parameters below are binary32 wire words.
 */
static inline int
uke_eva_hfi_dme_frame_config(uke_eva_u8 *config, size_t capacity, bool first_frame)
{
	static const uke_eva_u32 preset[] = {
		/* Identity detection, RANSAC and motion vector screening. */
		2, 50, 15, 0x3f000000, 3, 1000, 1000, 1,
		/* Motion screening, inlier tracking and image thresholds. */
		1, 0x40000000, 0x40400000, 1, 0, 0, 0x49cd1400, 0x3f000000,
		0x3f000000, 800, 10, 5, 0, 128, 128, 128,
		128, 128, 128, 128, 17, 0, 8192, 1,
		1, 52, 0, 0, 0, 0, 0, 0x2edbe6ff,
	};
	unsigned int i;

	if (!config)
		return -EINVAL;
	if (capacity < UKE_EVA_DME_FRAME_CONFIG_BYTES)
		return -EMSGSIZE;

	memset(config, 0, UKE_EVA_DME_FRAME_CONFIG_BYTES);
	for (i = 0; i < sizeof(preset) / sizeof(preset[0]); i++)
		uke_eva_hfi_put(config + 4 * i, preset[i]);
	uke_eva_hfi_put(config + 0x74, first_frame);
	return UKE_EVA_DME_FRAME_CONFIG_BYTES;
}

/*
 * The caller owns each mapped range and has already synchronized its input.
 * Pass the effective IOVA of each buffer, with no OEM userspace fence handles.
 */
static inline int
uke_eva_hfi_dme_frame_packet(uke_eva_u8 *packet, size_t capacity,
			    const struct uke_eva_dme_frame *frame)
{
	const struct uke_eva_dme_buffer *buffer;
	unsigned int i;

	if (!packet || !frame || !frame->session || frame->stream == (uke_eva_u32)-1 ||
	    !frame->transaction || (frame->transaction & UKE_EVA_HFI_KERNEL_FENCE_BIT))
		return -EINVAL;
	if (capacity < UKE_EVA_DME_FRAME_BYTES)
		return -EMSGSIZE;
	if (!frame->buffers[UKE_EVA_DME_SOURCE_SLOT].bytes ||
	    frame->buffers[UKE_EVA_DME_FRAME_CONFIG_SLOT].bytes != UKE_EVA_DME_FRAME_CONFIG_BYTES ||
	    frame->buffers[UKE_EVA_DME_STATS_SLOT].bytes != UKE_EVA_DME_STATS_BYTES)
		return -EINVAL;
	if (frame->buffers[UKE_EVA_DME_STATS_SLOT].iova % UKE_EVA_DME_STATS_ALIGNMENT)
		return -ERANGE;

	for (i = 0; i < UKE_EVA_DME_BUFFER_COUNT; i++) {
		buffer = &frame->buffers[i];
		if ((buffer->iova || buffer->bytes) &&
		    !uke_eva_hfi_iova_in_window(buffer->iova, buffer->bytes))
			return -ERANGE;
	}

	memset(packet, 0, UKE_EVA_DME_FRAME_BYTES);
	uke_eva_hfi_put(packet, UKE_EVA_DME_FRAME_BYTES);
	uke_eva_hfi_put(packet + 4, UKE_EVA_CMD_DME_FRAME);
	uke_eva_hfi_put(packet + 8, frame->session);
	uke_eva_hfi_put(packet + 12, frame->transaction);
	uke_eva_hfi_put(packet + 16, frame->client_tag);
	uke_eva_hfi_put(packet + 20, frame->client_tag >> 32);
	uke_eva_hfi_put(packet + 24, frame->transaction);
	uke_eva_hfi_put(packet + 28, frame->transaction >> 32);
	uke_eva_hfi_put(packet + 40, frame->stream);
	/* DME-only frame mode in the fitted client. */
	uke_eva_hfi_put(packet + 44, 1);

	for (i = 0; i < UKE_EVA_DME_BUFFER_COUNT; i++) {
		uke_eva_u8 *descriptor = packet + UKE_EVA_DME_FRAME_HEADER_BYTES +
					 i * UKE_EVA_DME_DESCRIPTOR_BYTES;

		uke_eva_hfi_put(descriptor, frame->buffers[i].iova);
		uke_eva_hfi_put(descriptor + 4, frame->buffers[i].bytes);
	}
	return UKE_EVA_DME_FRAME_BYTES;
}

/* Reserve the last MiB of the host allocation for firmware crash reports. */
_Static_assert(UKE_EVA_SFR_OFFSET % 4096 == 0, "HFI SFR alignment");
_Static_assert(UKE_EVA_TABLE_BYTES + UKE_EVA_QUEUE_COUNT * UKE_EVA_QUEUE_BYTES
	       <= UKE_EVA_SFR_OFFSET, "HFI SFR must not overlap the rings");

/* The caller supplies coherent memory and publishes it after initialization.
 * The cookie is opaque to the host parser. Keep it independent of pointers.
 */
static inline int uke_eva_hfi_init_queues(void *area, size_t bytes,
					 uke_eva_u64 iova, uke_eva_u64 cookie, bool cdsp)
{
	const size_t region = cdsp ? UKE_EVA_CDSP_BYTES : UKE_EVA_HOST_BYTES;
	uke_eva_u8 *table = area;
	unsigned int queue;

	if (!table || bytes < region || !iova || iova % 4096 || !cookie)
		return -EINVAL;
	if (iova > 0x100000000ULL - region)
		return -ERANGE;

	memset(table, 0, UKE_EVA_TABLE_BYTES);
	uke_eva_hfi_put(table + 4, UKE_EVA_TABLE_BYTES);
	uke_eva_hfi_put(table + 8, UKE_EVA_TABLE_HEADER_BYTES);
	uke_eva_hfi_put(table + 12, UKE_EVA_QUEUE_HEADER_BYTES);
	uke_eva_hfi_put(table + 16, UKE_EVA_QUEUE_COUNT);
	uke_eva_hfi_put(table + 20, UKE_EVA_QUEUE_COUNT);
	uke_eva_hfi_put(table + 24, cookie);
	uke_eva_hfi_put(table + 28, cookie >> 32);
	memcpy(table + 32, "msm_cvp", sizeof("msm_cvp"));

	for (queue = 0; queue < UKE_EVA_QUEUE_COUNT; queue++) {
		uke_eva_u8 *header = table + UKE_EVA_TABLE_HEADER_BYTES + queue * UKE_EVA_QUEUE_HEADER_BYTES;
		uke_eva_u32 address = iova + UKE_EVA_TABLE_BYTES + queue * UKE_EVA_QUEUE_BYTES;

		uke_eva_hfi_put(header, 1);
		uke_eva_hfi_put(header + 4, address);
		uke_eva_hfi_put(header + 8, 0x01010000 | queue);
		uke_eva_hfi_put(header + 12, UKE_EVA_QUEUE_BYTES / 4);
		uke_eva_hfi_put(header + 24, 1);
		uke_eva_hfi_put(header + 28, 1);
		/* The debug queue does not request an IRQ. */
		uke_eva_hfi_put(header + 32, queue != 2);
	}
	if (!cdsp) {
		uke_eva_u8 *sfr = table + UKE_EVA_SFR_OFFSET;

		memset(sfr, 0, UKE_EVA_SFR_BYTES);
		uke_eva_hfi_put(sfr, UKE_EVA_SFR_BYTES);
	}
	return 0;
}

static inline void uke_eva_hfi_sys_init(uke_eva_u8 packet[12])
{
	uke_eva_hfi_put(packet, 12);
	uke_eva_hfi_put(packet + 4, 0x00010001);
	uke_eva_hfi_put(packet + 8, 0);
}

/* Use the nonsecure Codec2 DME session profile recovered from fitted libeva.
 * The caller assigns a nonzero session cookie independently of pointers.
 */
static inline int uke_eva_hfi_session_packet(uke_eva_u8 *packet, size_t capacity,
					     enum uke_eva_hfi_session_transition step,
					     uke_eva_u32 cookie, uke_eva_u64 arp_iova)
{
	const struct uke_eva_hfi_session_operation *operation;

	if (!packet || !cookie || (unsigned int)step > UKE_EVA_SESSION_RELEASE_ARP ||
	    (step == UKE_EVA_SESSION_SET_ARP) != (arp_iova != 0))
		return -EINVAL;
	if (arp_iova % 4096 || arp_iova > 0x100000000ULL - UKE_EVA_ARP_BYTES)
		return -ERANGE;
	operation = &uke_eva_hfi_sessions[step];
	if (capacity < operation->command_bytes)
		return -EMSGSIZE;

	memset(packet, 0, operation->command_bytes);
	uke_eva_hfi_put(packet, operation->command_bytes);
	uke_eva_hfi_put(packet + 4, operation->command);
	uke_eva_hfi_put(packet + 8, cookie);
	if (step == UKE_EVA_SESSION_OPEN) {
		uke_eva_hfi_put(packet + 12, 2);
		uke_eva_hfi_put(packet + 16, (uke_eva_u32)-1);
	} else if (step == UKE_EVA_SESSION_SET_ARP) {
		uke_eva_hfi_put(packet + 40, arp_iova);
		uke_eva_hfi_put(packet + 44, UKE_EVA_ARP_BYTES);
	} else if (step == UKE_EVA_SESSION_RELEASE_ARP) {
		/* The OEM release-all request carries a single zero buffer index. */
		uke_eva_hfi_put(packet + 48, 1);
	}
	return operation->command_bytes;
}

static inline int uke_eva_hfi_session_command(uke_eva_u8 *packet, size_t capacity,
					      enum uke_eva_hfi_session_transition step,
					      uke_eva_u32 cookie)
{
	return uke_eva_hfi_session_packet(packet, capacity, step, cookie, 0);
}

static inline uke_eva_u32 uke_eva_hfi_load_shared(const uke_eva_u8 *field)
{
#ifdef __KERNEL__
	return le32_to_cpu(READ_ONCE(*(const __le32 *)field));
#else
	return uke_eva_hfi_get(field);
#endif
}

static inline void uke_eva_hfi_store_shared(uke_eva_u8 *field, uke_eva_u32 value)
{
#ifdef __KERNEL__
	WRITE_ONCE(*(__le32 *)field, cpu_to_le32(value));
#else
	uke_eva_hfi_put(field, value);
#endif
}

/* The caller supplies a trusted kernel-constructed packet and owns the
 * serialized producer and coherent host memory. The packet is copied before
 * advancing the producer, and notify is valid on success.
 */
static inline int uke_eva_hfi_enqueue(void *area, size_t bytes,
				      const uke_eva_u8 *packet, size_t packet_bytes,
				      bool *notify)
{
	const uke_eva_u32 words = UKE_EVA_QUEUE_BYTES / 4;
	uke_eva_u8 *header, *ring;
	uke_eva_u32 reader, writer, free_words;
	size_t offset, first;

	if (!area || (unsigned long)area % 4 || bytes < UKE_EVA_HOST_BYTES || !notify)
		return -EINVAL;
	if (!packet || packet_bytes < 8 || packet_bytes % 4 ||
	    packet_bytes > UKE_EVA_MSG_MAX_BYTES || uke_eva_hfi_get(packet) != packet_bytes)
		return -EINVAL;

	header = (uke_eva_u8 *)area + UKE_EVA_TABLE_HEADER_BYTES;
	ring = (uke_eva_u8 *)area + UKE_EVA_TABLE_BYTES;
	if (uke_eva_hfi_get(header + 12) != words)
		return -EPROTO;

	writer = uke_eva_hfi_load_shared(header + UKE_EVA_WRITE_INDEX_OFFSET);
	reader = uke_eva_hfi_load_shared(header + UKE_EVA_READ_INDEX_OFFSET);
	if (reader >= words || writer >= words)
		return -EPROTO;

	free_words = (reader + words - writer - 1) % words;
	if (free_words < packet_bytes / 4) {
		uke_eva_hfi_store_shared(header + UKE_EVA_TX_REQUEST_OFFSET, 1);
#ifdef __KERNEL__
		dma_mb();
#endif
		/* Cover a firmware read that raced the notification request. */
		reader = uke_eva_hfi_load_shared(header + UKE_EVA_READ_INDEX_OFFSET);
		if (reader >= words)
			return -EPROTO;
		free_words = (reader + words - writer - 1) % words;
		if (free_words < packet_bytes / 4)
			return -EAGAIN;
	}

#ifdef __KERNEL__
	dma_mb();
#endif
	uke_eva_hfi_store_shared(header + UKE_EVA_TX_REQUEST_OFFSET, 0);
	offset = (size_t)writer * 4;
	first = UKE_EVA_QUEUE_BYTES - offset;
	if (first > packet_bytes)
		first = packet_bytes;
	memcpy(ring + offset, packet, first);
	memcpy(ring, packet + first, packet_bytes - first);
#ifdef __KERNEL__
	dma_wmb();
#endif
	uke_eva_hfi_store_shared(header + UKE_EVA_WRITE_INDEX_OFFSET,
				 (writer + packet_bytes / 4) % words);
#ifdef __KERNEL__
	dma_mb();
#endif
	*notify = uke_eva_hfi_load_shared(header + UKE_EVA_RX_REQUEST_OFFSET) == 1;
	return 0;
}

static inline int uke_eva_hfi_enqueue_sys_init(void *area, size_t bytes, bool *notify)
{
	uke_eva_u8 packet[12];

	uke_eva_hfi_sys_init(packet);
	return uke_eva_hfi_enqueue(area, bytes, packet, sizeof(packet), notify);
}

/* The IRQ consumer snapshots the producer index, then uses dma_rmb() before
 * reading the coherent ring. Publish the returned consumer index only after
 * the copy completes. An invalid ring requires recovery by its owner.
 */
static inline int uke_eva_hfi_read_message(const uke_eva_u8 *ring,
					  size_t ring_bytes, uke_eva_u32 reader,
					  uke_eva_u32 writer, uke_eva_u8 *packet,
					  size_t capacity, uke_eva_u32 *next)
{
	size_t offset, available, first;
	uke_eva_u32 ring_words, bytes;

	if (!ring || !packet || !next || ring_bytes < 12 ||
	    ring_bytes > UKE_EVA_QUEUE_BYTES || ring_bytes % 4)
		return -EINVAL;

	ring_words = ring_bytes / 4;
	if (reader >= ring_words || writer >= ring_words)
		return -EPROTO;
	if (reader == writer)
		return -ENODATA;

	offset = (size_t)reader * 4;
	available = ((writer + ring_words - reader) % ring_words) * 4;
	bytes = uke_eva_hfi_get(ring + offset);
	if (bytes < 8 || bytes % 4 || bytes > available ||
	    bytes > UKE_EVA_MSG_MAX_BYTES)
		return -EPROTO;
	if (bytes > capacity)
		return -EMSGSIZE;

	first = ring_bytes - offset;
	if (first > bytes)
		first = bytes;
	memcpy(packet, ring + offset, first);
	memcpy(packet + first, ring, bytes - first);
	/* The validated size remains authoritative after reading shared memory. */
	uke_eva_hfi_put(packet, bytes);
	*next = (reader + bytes / 4) % ring_words;
	return bytes;
}

static inline int uke_eva_hfi_sys_init_result(const uke_eva_u8 *packet,
					     size_t bytes)
{
	if (!packet || bytes < 8 || bytes % 4 || bytes > UKE_EVA_MSG_MAX_BYTES ||
	    uke_eva_hfi_get(packet) != bytes)
		return -EPROTO;
	if (uke_eva_hfi_get(packet + 4) != UKE_EVA_MSG_SYS_INIT_DONE)
		return -ENOMSG;
	if (bytes < 16 || uke_eva_hfi_get(packet + 12) > (bytes - 16) / 4)
		return -EPROTO;
	if (uke_eva_hfi_get(packet + 8))
		return -EREMOTEIO;
	return 0;
}

/* Cliffs HFI notifications have seven mandatory words. A system fault
 * applies even when the session has not been established yet.
 */
static inline int uke_eva_hfi_event_result(const uke_eva_u8 *packet, size_t bytes,
					   uke_eva_u32 session)
{
	uke_eva_u32 code;

	if (!packet || bytes < 28 || bytes % 4 || bytes > UKE_EVA_MSG_MAX_BYTES ||
	    uke_eva_hfi_get(packet) != bytes ||
	    uke_eva_hfi_get(packet + 4) != UKE_EVA_MSG_EVENT_NOTIFY)
		return -EPROTO;

	switch (uke_eva_hfi_get(packet + 12)) {
	case UKE_EVA_EVENT_SYS_ERROR:
		return -EREMOTEIO;
	case UKE_EVA_EVENT_SESSION_ERROR:
		if (!session || uke_eva_hfi_get(packet + 8) != session)
			return -ESTALE;
		code = uke_eva_hfi_get(packet + 16);
		if (code == UKE_EVA_ERROR_INVALID_SCALE_FACTOR ||
		    code == UKE_EVA_ERROR_UPSCALE_NOT_SUPPORTED)
			return -ENOMSG;
		return -EREMOTEIO;
	default:
		return -ENOMSG;
	}
}

static inline int uke_eva_hfi_session_result(const uke_eva_u8 *packet, size_t bytes,
					     enum uke_eva_hfi_session_transition step,
					     uke_eva_u32 cookie)
{
	const struct uke_eva_hfi_session_operation *operation;

	if (!cookie || (unsigned int)step > UKE_EVA_SESSION_RELEASE_ARP)
		return -EINVAL;
	if (!packet || bytes < 8 || bytes % 4 || bytes > UKE_EVA_MSG_MAX_BYTES ||
	    uke_eva_hfi_get(packet) != bytes)
		return -EPROTO;
	operation = &uke_eva_hfi_sessions[step];
	if (uke_eva_hfi_get(packet + 4) != operation->reply)
		return -ENOMSG;
	if (bytes < operation->minimum_reply_bytes ||
	    (step == UKE_EVA_SESSION_END && bytes != operation->minimum_reply_bytes))
		return -EPROTO;
	if (uke_eva_hfi_get(packet + 8) != cookie)
		return -ESTALE;
	if (step == UKE_EVA_SESSION_OPEN && uke_eva_hfi_get(packet + 16) > (bytes - 20) / 4)
		return -EPROTO;
	return uke_eva_hfi_get(packet + 12) ? -EREMOTEIO : 0;
}

static inline int uke_eva_hfi_dme_result_header(const uke_eva_u8 *packet, size_t bytes,
					       uke_eva_u32 message, uke_eva_u32 session)
{
	if (!session)
		return -EINVAL;
	if (!packet || bytes < 8 || bytes % 4 || bytes > UKE_EVA_MSG_MAX_BYTES ||
	    uke_eva_hfi_get(packet) != bytes)
		return -EPROTO;
	if (uke_eva_hfi_get(packet + 4) != message)
		return -ENOMSG;
	if (bytes < 48)
		return -EPROTO;
	if (uke_eva_hfi_get(packet + 8) != session)
		return -ESTALE;
	return 0;
}

static inline int uke_eva_hfi_dme_frame_result(const uke_eva_u8 *packet, size_t bytes,
					      uke_eva_u32 session, uke_eva_u64 transaction)
{
	uke_eva_u64 completed;
	int ret;

	if (!transaction || (transaction & UKE_EVA_HFI_KERNEL_FENCE_BIT))
		return -EINVAL;
	ret = uke_eva_hfi_dme_result_header(packet, bytes, UKE_EVA_MSG_DME_FRAME, session);
	if (ret)
		return ret;

	completed = uke_eva_hfi_get(packet + 28) |
		    (uke_eva_u64)uke_eva_hfi_get(packet + 32) << 32;
	if (completed != transaction)
		return -ESTALE;
	return uke_eva_hfi_get(packet + 12) ? -EREMOTEIO : 0;
}

static inline int uke_eva_hfi_dme_control_result(const uke_eva_u8 *packet, size_t bytes,
						uke_eva_u32 message, uke_eva_u32 session,
						uke_eva_u32 transaction)
{
	int ret;

	if (!transaction)
		return -EINVAL;
	ret = uke_eva_hfi_dme_result_header(packet, bytes, message, session);
	if (ret)
		return ret;
	if (uke_eva_hfi_get(packet + 16) != transaction)
		return -ESTALE;
	return uke_eva_hfi_get(packet + 12) ? -EREMOTEIO : 0;
}

#endif
