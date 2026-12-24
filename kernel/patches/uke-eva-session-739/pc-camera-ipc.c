// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cliffs IPCLite v1 and SYNX wire replay against the prepared EVA reader.
 * Layout and message formats: Qualcomm Innovation Center, Inc., 2021-2023,
 * GPL-2.0-only, msm/synx/{ipclite,synx_global,synx_util}.c.
 * This image is process-private. No shared mappings or live peer resets.
 */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "uke-eva-hfi.h"

typedef uint64_t dma_addr_t;
#include "eva-pair.h"

typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define __iomem
#define readl(p) (*(const u32 *)(p))
#define memcpy_fromio memcpy
#include "eva-reader.h"

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Little endian host required");
enum { RAM = 1024 * 1024, GLOBAL = 8192, FIRST = 135168, PART = 32768,
       DESC = 1024, FIFO = 8192, SLOT = 8, OBJECTS = 4096, SYNX_TABLE = GLOBAL + 520 };
static u32 image[RAM / 4];
static const u32 links[][2] = { {0,0}, {0,5}, {0,6}, {0,7}, {5,6}, {5,7}, {6,7} };
_Static_assert(SYNX_TABLE + OBJECTS * 24 <= FIRST, "SYNX table outside global region");
_Static_assert(FIRST + EVA_IPC_LINKS * PART <= RAM, "IPCLite partition overflow");

static u32 *partition(unsigned i)
{
	assert(i < EVA_IPC_LINKS);
	return image + (FIRST + i * PART) / 4;
}

static int prepare(void)
{
	const u32 toc[] = { ~3U,1,1,0,3,0,0,0,0,0,0,0,256,264,288,296 };
	const u32 info[] = { 255,225,4096,131072,3,254,254,0,7,24 };
	const u32 global[] = { 255,4096,126976 };

	for (unsigned i = 0; i < RAM / 4; i++)
		if (image[i])
			return -EBUSY;
	memcpy(image + 64, info, sizeof(info));
	memcpy(image + 1024, global, sizeof(global));
	image[GLOBAL / 4] = BIT(0); /* SYNX index zero is reserved. */
	for (unsigned i = 0; i < EVA_IPC_LINKS; i++) {
		const u32 entry[] = { FIRST + i * PART, PART, 3, links[i][0], links[i][1], 0 };
		const u32 desc[] = { !i, DESC, 3072, 4096, FIFO, i ? 12288 : 4096, FIFO,
				     !i ? 2 : (links[i][0] ? 0 : 1) };

		memcpy(image + 74 + i * 6, entry, sizeof(entry));
		memcpy(partition(i), desc, sizeof(desc));
	}
	memcpy(image, toc, sizeof(toc));
	return 0;
}

/* One slot stays unused to distinguish a full FIFO from an empty one.
 * Each direction has a separate read/write pair except APSS loopback.
 */
static int transfer(unsigned from, unsigned to, bool send, uint64_t *msg)
{
	unsigned lo = from < to ? from : to, hi = from < to ? to : from;
	unsigned i;

	for (i = 0; i < EVA_IPC_LINKS; i++)
		if (links[i][0] == lo && links[i][1] == hi)
			break;
	if (i == EVA_IPC_LINKS)
		return -ENODEV;
	u32 *p = partition(i);
	if (p[7] != 2)
		return -ENOTCONN;
	unsigned rev = from > to;
	u32 *d = p + DESC / 4 + 2 * rev;
	u32 tail = d[0], head = d[1];
	if (tail >= FIFO || head >= FIFO || ((tail | head) % SLOT))
		return -EPROTO;
	u32 *fifo = p + (rev ? 12288 : 4096) / 4;
	if (send) {
		if ((head + SLOT) % FIFO == tail)
			return -ENOSPC;
		memcpy(fifo + head / 4, msg, SLOT);
		d[1] = (head + SLOT) % FIFO;
	} else {
		if (tail == head)
			return -EAGAIN;
		memcpy(msg, fifo + tail / 4, SLOT);
		d[0] = (tail + SLOT) % FIFO;
	}
	return 0;
}

static void exercise(unsigned from, unsigned to)
{
	uint64_t msg, rx;
	const u32 handle = BIT(20) | 1; /* global APSS handle, index 1 */
	const uint64_t signal = (uint64_t)handle << 32 | 2; /* SIGNALED_SUCCESS */
	assert(transfer(from, to, false, &rx) == -EAGAIN);
	for (unsigned i = 1; i < FIFO / SLOT; i++) {
		msg = signal + ((uint64_t)(i - 1) << 32);
		assert(!transfer(from, to, true, &msg));
	}
	assert(transfer(from, to, true, &msg) == -ENOSPC);
	for (unsigned i = 1; i < FIFO / SLOT; i++) {
		assert(!transfer(from, to, false, &rx));
		assert((u32)rx == 2 && rx >> 32 == handle + i - 1);
	}
	msg = (uint64_t)handle << 32 | 4; /* SIGNALED_CANCEL at wrap */
	assert(!transfer(from, to, true, &msg));
	assert(!transfer(from, to, false, &rx) && rx == msg);
	assert(transfer(from, to, false, &rx) == -EAGAIN);
}

/* Synthetic replies exercise the parser. No DMA mappings or firmware execution. */
static void exercise_pair(u32 bytes)
{
	struct uke_eva_dma queues = { 0 };
	struct uke_eva_dme_dma_pair *pair = &queues.dme_pair;
	struct uke_eva_dme_frame frame = { .session = 1, .transaction = 0x100000001ULL };
	unsigned char config[UKE_EVA_DME_FRAME_CONFIG_BYTES], stats[UKE_EVA_DME_STATS_BYTES];
	unsigned char packet[UKE_EVA_DME_FRAME_BYTES], reply[48] = { 0 };
	const uint64_t base = UKE_EVA_IOVA_START;
	const u32 step = 1 << 20;

	assert(uke_eva_hfi_session_packet(packet, sizeof(packet), UKE_EVA_SESSION_OPEN,
					  frame.session, 0) == 32);
	/* Fitted nonsecure OPEN, all kernels, no DSP access. */
	const u32 open[8] = { 32, 0x10007, 1, 2, UINT32_MAX, 0, 0, 0 };
	assert(!memcmp(packet, open, sizeof(open)));
	/* A system failure before OPEN completion must also reach the caller. */
	const u32 fatal[7] = { 28, 0x21001, 0, 1, 1, 0, 0 };
	assert(uke_eva_hfi_event_result((const unsigned char *)fatal, sizeof(fatal), 0) == -EREMOTEIO);
	assert(uke_eva_hfi_event_result((const unsigned char *)fatal, sizeof(fatal), 1) == -EREMOTEIO);
	uke_eva_hfi_put(reply, 24);
	uke_eva_hfi_put(reply + 4, 0x20006);
	uke_eva_hfi_put(reply + 8, frame.session);
	assert(!uke_eva_hfi_session_result(reply, 24, UKE_EVA_SESSION_OPEN, frame.session));
	uke_eva_hfi_put(reply + 16, 2);
	assert(uke_eva_hfi_session_result(reply, 24, UKE_EVA_SESSION_OPEN, frame.session) == -EPROTO);
	memset(reply, 0, sizeof(reply));

	assert(uke_eva_dma_dme_pair_frame(&queues, 0, frame.buffers) == -ENODATA);
	assert(uke_eva_dma_dme_pair_frame(&queues, 2, frame.buffers) == -EINVAL);
	pair->config = (struct uke_eva_dme_dma_region){ config, base + 6 * step, sizeof(config) };
	pair->stats = (struct uke_eva_dme_dma_region){ stats, base + 7 * step, sizeof(stats) };
	for (unsigned i = 0; i < 2; i++, frame.transaction++) {
		uint64_t src = base + 3 * i * step;
		struct uke_eva_dme_dma_image *img = &pair->images[i];

		img->source = (struct uke_eva_dme_dma_region){ NULL, src, bytes };
		img->warped = (struct uke_eva_dme_dma_region){ NULL, src + step, bytes };
		img->context = (struct uke_eva_dme_dma_region){ NULL, src + 2 * step, UKE_EVA_DME_CONTEXT_BYTES };
		memset(stats, 0xff, sizeof(stats));
		assert(!uke_eva_dma_dme_pair_frame(&queues, i, frame.buffers));
		assert(uke_eva_hfi_get(config + 0x74) == !i);
		for (unsigned j = 0; j < sizeof(stats); j++)
			assert(!stats[j]);
		assert(uke_eva_hfi_dme_frame_packet(packet, sizeof(packet), &frame) == 580);
		assert(uke_eva_hfi_get(packet + 4) == 0x04011041);
		assert(uke_eva_hfi_get(packet + 24) == i + 1 && uke_eva_hfi_get(packet + 28) == 1);
		const u32 addresses[12] = { src, src + step, i ? base : 0, base, src + 2 * step,
					    base + 2 * step, 0, 0, 0, base + 6 * step, base + 7 * step, 0 };
		const u32 sizes[12] = { bytes, bytes, i ? bytes : 0, bytes, 0xaa00, 0xaa00,
					0, 0, 0, 244, 1024, 0 };
		for (unsigned j = 0; j < 12; j++) {
			const unsigned char *desc = packet + 52 + 44 * j;

			assert(uke_eva_hfi_get(desc) == addresses[j]);
			assert(uke_eva_hfi_get(desc + 4) == sizes[j]);
		}
		frame.buffers[10].iova++;
		assert(uke_eva_hfi_dme_frame_packet(packet, sizeof(packet), &frame) == -ERANGE);

		uke_eva_hfi_put(reply, sizeof(reply));
		uke_eva_hfi_put(reply + 4, 0x04021050);
		uke_eva_hfi_put(reply + 8, frame.session);
		uke_eva_hfi_put(reply + 28, i + 1);
		uke_eva_hfi_put(reply + 32, 1);
		assert(!uke_eva_hfi_dme_frame_result(reply, sizeof(reply), 1, frame.transaction));
		assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), 2, frame.transaction) == -ESTALE);
		assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), 1, i + 1) == -ESTALE);
		assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), 1, frame.transaction - 1) == -ESTALE);
		assert(uke_eva_hfi_dme_frame_result(reply, 44, 1, frame.transaction) == -EPROTO);
		uke_eva_hfi_put(reply + 12, 1);
		assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), 1, frame.transaction) == -EREMOTEIO);
		uke_eva_hfi_put(reply + 12, 0);
	}
}

#ifdef TEST_EVA_OWNER
#include "pc-camera-owner.h"
#endif

int main(void)
{
	struct eva_ipc_sample s;
	struct uke_eva_dme_nv12_layout layout;
	unsigned char packet[UKE_EVA_DME_CONFIG_BYTES];
	uint64_t msg = 0;

#ifdef TEST_EVA_OWNER
	exercise_owner();
	exercise_session_gate();
#endif
	assert(eva_ipc_snapshot(image, &s) == -ENODATA);
	image[RAM / 4 - 1] = 1;
	assert(prepare() == -EBUSY && !image[1]);
	image[RAM / 4 - 1] = 0;
	assert(!prepare() && prepare() == -EBUSY);
	assert(!eva_ipc_snapshot(image, &s));
	assert(transfer(0, 8, true, &msg) == -ENODEV);
	for (unsigned i = 0; i < EVA_IPC_LINKS; i++) {
		u32 *p = partition(i);
		if (i)
			assert(transfer(links[i][0], links[i][1], true, &msg) == -ENOTCONN);
		p[7] = 2; /* simulate both endpoints ready in private memory */
		exercise(links[i][0], links[i][1]);
		if (i)
			exercise(links[i][1], links[i][0]);
		for (unsigned j = 0; j < 4; j++)
			assert(!p[DESC / 4 + j]);
	}
	u32 *d = partition(2) + DESC / 4;
	d[0] = 1;
	assert(transfer(0, 6, true, &msg) == -EPROTO);
	d[0] = FIFO;
	assert(transfer(0, 6, false, &msg) == -EPROTO);
	d[0] = 0;
	assert(!eva_ipc_snapshot(image, &s));
	assert(!uke_eva_dme_nv12_layout(640, 480, &layout) && layout.total_bytes == 460800);
	assert(uke_eva_hfi_dme_config_packet(packet, sizeof(packet), 1, 0, 640, 480) ==
	       UKE_EVA_DME_CONFIG_BYTES);
	assert(uke_eva_hfi_get(packet + 4) == UKE_EVA_CMD_DME_CONFIG);
	assert(uke_eva_hfi_dme_config_packet(packet, sizeof(packet) - 1, 1, 0, 640, 480) == -EMSGSIZE);
	exercise_pair(layout.total_bytes);
	puts("EVA synthetic session, DME pair descriptors and completion checks passed");
	puts("Private IPCLite replay: 7 links, 13 directions, SYNX success/cancel and EVA DME config passed");
	return 0;
}
