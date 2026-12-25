// SPDX-License-Identifier: GPL-2.0-only

#include <linux/dma-mapping.h>
#include <linux/limits.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/unaligned.h>

#include "uke-fs19xx-vi-port.h"
#include "uke-fs19xx-vi-read.h"
#include "uke-fs19xx-vi-session.h"

struct uke_vi_session {
	struct device *dma_dev;
	struct uke_vi_port *port;
	void *buffer;
	dma_addr_t address;
	bool attempted;
};

static_assert(UKE_VI_FRAME_BYTES == UKE_VI_CHANNELS * sizeof(__le32));
static_assert(sizeof(__le32) == UKE_VI_HALVES * sizeof(__le16));
static_assert(UKE_VI_MAX_READ_BYTES / UKE_VI_FRAME_BYTES <= U16_MAX);

/* Only one diagnostic allocation can be retained after a DSP fault. */
static struct uke_vi_session *vi_dma_owner;

struct uke_vi_session *uke_vi_session_open(gpr_device_t *gdev, struct device *dma_dev)
{
	struct uke_vi_session *session;
	struct uke_vi_port *port;
	int ret;

	session = kzalloc_obj(*session);
	if (!session)
		return ERR_PTR(-ENOMEM);
	if (cmpxchg_acquire(&vi_dma_owner, NULL, session)) {
		kfree(session);
		return ERR_PTR(-EBUSY);
	}

	session->buffer = dma_alloc_coherent(dma_dev, UKE_VI_MAX_READ_BYTES,
					     &session->address, GFP_KERNEL);
	if (!session->buffer) {
		ret = -ENOMEM;
		goto release_owner;
	}

	port = uke_vi_port_open(gdev, dma_dev);
	if (IS_ERR(port)) {
		ret = PTR_ERR(port);
		dma_free_coherent(dma_dev, UKE_VI_MAX_READ_BYTES,
				  session->buffer, session->address);
		goto release_owner;
	}
	session->dma_dev = get_device(dma_dev);
	session->port = port;
	/* Keep the single-owner guard resident if unbind loses the DSP ack. */
	__module_get(THIS_MODULE);
	return session;

release_owner:
	smp_store_release(&vi_dma_owner, NULL);
	kfree(session);
	return ERR_PTR(ret);
}

static void uke_vi_accumulate_halfword(struct uke_vi_halfword_stats *stats, int sample)
{
	/* Widen before negating S16_MIN. The largest possible peak is 32768. */
	unsigned int magnitude = sample < 0 ? -sample : sample;

	if (sample < 0)
		stats->negative++;
	else if (sample > 0)
		stats->positive++;
	if (magnitude > stats->peak)
		stats->peak = magnitude;
}

static void uke_vi_collect_halfwords(const u8 *frame, struct uke_vi_snapshot *snapshot,
				     unsigned int sample_stride, unsigned int channel_stride)
{
	unsigned int sample, lane;

	memset(snapshot->words, 0, sizeof(snapshot->words));
	for (sample = 0; sample < snapshot->frames; sample++, frame += sample_stride) {
		for (lane = 0; lane < UKE_VI_CHANNELS; lane++) {
			const u8 *word = frame + lane * channel_stride;
			struct uke_vi_word_stats *stats = &snapshot->words[lane];
			int low = (s16)get_unaligned_le16(word);
			int high = (s16)get_unaligned_le16(word + sizeof(__le16));

			uke_vi_accumulate_halfword(&stats->half[0], low);
			uke_vi_accumulate_halfword(&stats->half[1], high);
			if (!low || !high)
				continue;
			if ((low < 0) == (high < 0))
				stats->agree++;
			else
				stats->oppose++;
		}
	}
}

int uke_vi_session_sample(struct uke_vi_session *session, struct uke_vi_snapshot *snapshot,
			  bool halfword_stats)
{
	const u8 *frame = session->buffer;
	enum uke_vi_pcm_layout layout = UKE_VI_PCM_NONE;
	unsigned int sample_stride, channel_stride;
	unsigned int channel, sample;
	int ret;

	if (session->attempted)
		return -EALREADY;
	session->attempted = true;

	ret = uke_vi_port_map(session->port, session->address);
	if (!ret)
		ret = uke_vi_port_register_format(session->port);
	if (!ret)
		ret = uke_vi_port_start(session->port);
	if (!ret)
		ret = uke_vi_port_read(session->port, &layout);
	if (ret <= 0)
		return ret ?: -ENODATA;
	if (ret > UKE_VI_MAX_READ_BYTES / UKE_VI_FRAME_BYTES)
		return -EPROTO;

	switch (layout) {
	case UKE_VI_PCM_INTERLEAVED:
		sample_stride = UKE_VI_FRAME_BYTES;
		channel_stride = sizeof(__le32);
		break;
	case UKE_VI_PCM_DEINTERLEAVED_PACKED:
		/* The endpoint packs each full-buffer channel plane without padding. */
		sample_stride = sizeof(__le32);
		channel_stride = ret * sizeof(__le32);
		break;
	default:
		return -EPROTO;
	}

	snapshot->frames = ret;
	if (halfword_stats) {
		uke_vi_collect_halfwords(frame, snapshot, sample_stride, channel_stride);
		return 0;
	}
	for (channel = 0; channel < UKE_VI_CHANNELS; channel++) {
		s32 value = get_unaligned_le32(frame + channel * channel_stride);

		snapshot->minimum[channel] = value;
		snapshot->maximum[channel] = value;
	}
	for (sample = 1; sample < snapshot->frames; sample++) {
		frame += sample_stride;
		for (channel = 0; channel < UKE_VI_CHANNELS; channel++) {
			s32 value = get_unaligned_le32(frame + channel * channel_stride);

			snapshot->minimum[channel] = min(snapshot->minimum[channel], value);
			snapshot->maximum[channel] = max(snapshot->maximum[channel], value);
		}
	}
	return 0;
}

int uke_vi_session_close(struct uke_vi_session *session, bool *graph_closed)
{
	int ret;

	ret = uke_vi_port_close(session->port, graph_closed);
	if (ret)
		return ret;

	memzero_explicit(session->buffer, UKE_VI_MAX_READ_BYTES);
	dma_free_coherent(session->dma_dev, UKE_VI_MAX_READ_BYTES,
			  session->buffer, session->address);
	put_device(session->dma_dev);
	smp_store_release(&vi_dma_owner, NULL);
	kfree(session);
	module_put(THIS_MODULE);
	return 0;
}

void uke_vi_session_quarantine(struct uke_vi_session *session)
{
	/* Drain the callback before the GPR transport goes away. The DSP
	 * may still own the buffer. Keep its page until a physical restart.
	 */
	uke_vi_port_detach(session->port);
	session->port = NULL;
}
