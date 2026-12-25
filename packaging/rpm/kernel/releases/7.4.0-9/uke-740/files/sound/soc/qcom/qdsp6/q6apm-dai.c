// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2021, Linaro Limited

#include <linux/init.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <linux/mutex.h>
#include <sound/pcm.h>
#include <asm/dma.h>
#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <sound/pcm_params.h>
#include "q6apm.h"

#define DRV_NAME "q6apm-dai"
#define POS_BUFFER_BYTES	4096

#define PLAYBACK_MIN_NUM_PERIODS	2
#define PLAYBACK_MAX_NUM_PERIODS	8
#define PLAYBACK_MAX_PERIOD_SIZE	65536
#define PLAYBACK_MIN_PERIOD_SIZE	128
#define CAPTURE_MIN_NUM_PERIODS		2
#define CAPTURE_MAX_NUM_PERIODS		8
#define CAPTURE_MAX_PERIOD_SIZE		65536
#define CAPTURE_MIN_PERIOD_SIZE		6144
#define BUFFER_BYTES_MAX (PLAYBACK_MAX_NUM_PERIODS * PLAYBACK_MAX_PERIOD_SIZE)
#define BUFFER_BYTES_MIN (PLAYBACK_MIN_NUM_PERIODS * PLAYBACK_MIN_PERIOD_SIZE)
#define COMPR_PLAYBACK_MAX_FRAGMENT_SIZE (128 * 1024)
#define COMPR_PLAYBACK_MAX_NUM_FRAGMENTS (16 * 4)
#define COMPR_PLAYBACK_MIN_FRAGMENT_SIZE (8 * 1024)
#define COMPR_PLAYBACK_MIN_NUM_FRAGMENTS (4)
#define SID_MASK_DEFAULT	0xF

static const struct snd_compr_codec_caps q6apm_compr_caps = {
	.num_descriptors = 1,
	.descriptor[0].max_ch = 2,
	.descriptor[0].sample_rates = {	8000, 11025, 12000, 16000, 22050,
					24000, 32000, 44100, 48000, 88200,
					96000, 176400, 192000 },
	.descriptor[0].num_sample_rates = 13,
	.descriptor[0].bit_rate[0] = 320,
	.descriptor[0].bit_rate[1] = 128,
	.descriptor[0].num_bitrates = 2,
	.descriptor[0].profiles = 0,
	.descriptor[0].modes = SND_AUDIOCHANMODE_MP3_STEREO,
	.descriptor[0].formats = 0,
};

enum stream_state {
	Q6APM_STREAM_IDLE = 0,
	Q6APM_STREAM_STOPPED,
	Q6APM_STREAM_RUNNING,
};

enum q6apm_drain_state {
	Q6APM_DRAIN_IDLE,
	Q6APM_DRAIN_QUEUED,
	Q6APM_DRAIN_SENT,
	Q6APM_DRAIN_DONE,
	Q6APM_DRAIN_FAILED,
};

struct q6apm_dai_rtd {
	struct snd_pcm_substream *substream;
	struct snd_compr_stream *cstream;
	struct snd_codec codec;
	struct snd_compr_params codec_param;
	struct snd_dma_buffer dma_buffer;
	struct sh_mem_pull_push_mode_position_buffer *pos_buffer;
	uint32_t last_pos_index;
	phys_addr_t phys;
	phys_addr_t pos_phys;
	unsigned int pcm_size;
	unsigned int push_pull_size;
	unsigned int pcm_count;
	unsigned int periods;
	uint64_t bytes_sent;
	uint64_t bytes_received;
	uint64_t copied_total;
	u32 compr_slot;
	u32 discard_bytes;
	uint16_t bits_per_sample;
	snd_pcm_uframes_t queue_ptr;
	bool next_track;
	enum stream_state state;
	struct q6apm_graph *graph;
	struct mutex lock;
	enum q6apm_drain_state drain;
	struct work_struct drain_work;
	spinlock_t pcm_period_lock;
	struct work_struct pcm_period_work;
	bool pcm_period_closed;
	bool defer_capture_reads;
	bool capture_active;
	struct work_struct capture_start_work;
};

struct q6apm_dai_data {
	long long sid;
};

static const struct snd_pcm_hardware q6apm_dai_hardware_capture = {
	.info =                 (SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_BLOCK_TRANSFER |
				 SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_INTERLEAVED |
				 SNDRV_PCM_INFO_PAUSE | SNDRV_PCM_INFO_RESUME |
				 SNDRV_PCM_INFO_NO_REWINDS | SNDRV_PCM_INFO_SYNC_APPLPTR |
				 SNDRV_PCM_INFO_BATCH),
	.formats =              (SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE),
	.rates =                SNDRV_PCM_RATE_8000_48000,
	.rate_min =             8000,
	.rate_max =             48000,
	.channels_min =         2,
	.channels_max =         4,
	.buffer_bytes_max =     CAPTURE_MAX_NUM_PERIODS * CAPTURE_MAX_PERIOD_SIZE,
	.period_bytes_min =	CAPTURE_MIN_PERIOD_SIZE,
	.period_bytes_max =     CAPTURE_MAX_PERIOD_SIZE,
	.periods_min =          CAPTURE_MIN_NUM_PERIODS,
	.periods_max =          CAPTURE_MAX_NUM_PERIODS,
	.fifo_size =            0,
};

static const struct snd_pcm_hardware q6apm_dai_hardware_playback = {
	.info =                 (SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_BLOCK_TRANSFER |
				 SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_INTERLEAVED |
				 SNDRV_PCM_INFO_PAUSE | SNDRV_PCM_INFO_RESUME |
				 SNDRV_PCM_INFO_NO_REWINDS | SNDRV_PCM_INFO_SYNC_APPLPTR |
				 SNDRV_PCM_INFO_BATCH),
	.formats =              (SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE |
				 SNDRV_PCM_FMTBIT_S32_LE),
	.rates =                SNDRV_PCM_RATE_8000_192000,
	.rate_min =             8000,
	.rate_max =             192000,
	.channels_min =         2,
	.channels_max =         8,
	.buffer_bytes_max =     (PLAYBACK_MAX_NUM_PERIODS * PLAYBACK_MAX_PERIOD_SIZE),
	.period_bytes_min =	PLAYBACK_MIN_PERIOD_SIZE,
	.period_bytes_max =     PLAYBACK_MAX_PERIOD_SIZE,
	.periods_min =          PLAYBACK_MIN_NUM_PERIODS,
	.periods_max =          PLAYBACK_MAX_NUM_PERIODS,
	.fifo_size =            0,
};

/* The ordered GPR receive worker must remain free to deliver APM replies.
 * snd_pcm_period_elapsed() may sleep on the PCM stream mutex held by STOP.
 */
static void q6apm_pcm_period_work(struct work_struct *work)
{
	struct q6apm_dai_rtd *prtd = container_of(work, struct q6apm_dai_rtd,
					       pcm_period_work);

	snd_pcm_period_elapsed(prtd->substream);
}

static void q6apm_pcm_capture_start_work(struct work_struct *work)
{
	struct q6apm_dai_rtd *prtd = container_of(work, struct q6apm_dai_rtd,
					       capture_start_work);
	struct snd_pcm_substream *substream = prtd->substream;
	unsigned int i;

	for (i = 0; i < substream->runtime->periods; i++) {
		if (!READ_ONCE(prtd->capture_active))
			return;
		if (q6apm_read(prtd->graph) < 0) {
			WRITE_ONCE(prtd->capture_active, false);
			snd_pcm_stop_xrun(substream);
			return;
		}
	}
}

static void q6apm_pcm_period_elapsed(struct q6apm_dai_rtd *prtd)
{
	unsigned long flags;

	spin_lock_irqsave(&prtd->pcm_period_lock, flags);
	if (!prtd->pcm_period_closed)
		queue_work(system_dfl_wq, &prtd->pcm_period_work);
	spin_unlock_irqrestore(&prtd->pcm_period_lock, flags);
}

/* PCM close/error paths run after core stream operations release their lock.
 * Serialize the last enqueue before waiting; never wait under the queue gate.
 */
static void q6apm_pcm_period_quiesce(struct q6apm_dai_rtd *prtd)
{
	unsigned long flags;

	spin_lock_irqsave(&prtd->pcm_period_lock, flags);
	prtd->pcm_period_closed = true;
	WRITE_ONCE(prtd->capture_active, false);
	spin_unlock_irqrestore(&prtd->pcm_period_lock, flags);
	if (prtd->defer_capture_reads)
		cancel_work_sync(&prtd->capture_start_work);
	cancel_work_sync(&prtd->pcm_period_work);
}

static void event_handler(uint32_t opcode, uint32_t token, void *payload, void *priv)
{
	struct q6apm_dai_rtd *prtd = priv;

	switch (opcode) {
	case APM_CLIENT_EVENT_WATERMARK_EVENT:
		q6apm_pcm_period_elapsed(prtd);
		break;
	case APM_CLIENT_EVENT_CMD_EOS_DONE:
		WRITE_ONCE(prtd->state, Q6APM_STREAM_STOPPED);
		break;
	case APM_CLIENT_EVENT_DATA_WRITE_DONE:
		q6apm_pcm_period_elapsed(prtd);

		break;
	case APM_CLIENT_EVENT_DATA_READ_DONE:
		if (prtd->defer_capture_reads && !READ_ONCE(prtd->capture_active))
			break;
		q6apm_pcm_period_elapsed(prtd);
		if (READ_ONCE(prtd->state) == Q6APM_STREAM_RUNNING &&
		    (!prtd->defer_capture_reads || READ_ONCE(prtd->capture_active)))
			q6apm_read(prtd->graph);

		break;
	default:
		break;
	}
}

/*
 * ALSA enters DRAINING after trigger returns. Serialize the notification
 * with that transition without blocking the ordered GPR receive worker.
 */
static void q6apm_compr_drain_work(struct work_struct *work)
{
	struct q6apm_dai_rtd *prtd = container_of(work, struct q6apm_dai_rtd,
						  drain_work);
	struct snd_compr_stream *stream = prtd->cstream;

	guard(mutex)(&stream->device->lock);
	guard(mutex)(&prtd->lock);

	if (prtd->drain == Q6APM_DRAIN_FAILED) {
		/* Submission already stopped. Wake readers without reporting EOS. */
		prtd->drain = Q6APM_DRAIN_IDLE;
		stream->partial_drain = false;
		stream->runtime->state = SNDRV_PCM_STATE_XRUN;
		snd_compr_fragment_elapsed(stream);
	} else if (prtd->drain == Q6APM_DRAIN_DONE) {
		prtd->drain = Q6APM_DRAIN_IDLE;
		if (!stream->partial_drain)
			prtd->state = Q6APM_STREAM_STOPPED;
		snd_compr_drain_notify(stream);
	}
}

/* One outstanding buffer per stream. Called with prtd->lock held. */
static int q6apm_compr_submit(struct q6apm_dai_rtd *prtd, u32 flags)
{
	u64 left;
	u32 len;
	int ret;

	if (prtd->drain == Q6APM_DRAIN_FAILED)
		return -EPIPE;
	if (prtd->drain == Q6APM_DRAIN_SENT || prtd->drain == Q6APM_DRAIN_DONE)
		return 0;
	if (prtd->bytes_sent > prtd->bytes_received || prtd->copied_total > prtd->bytes_sent)
		return -EIO;

	left = prtd->bytes_received - prtd->bytes_sent;
	/* Each write consumes a whole DSP slot, even for a short tail. */
	if (left && prtd->copied_total == prtd->bytes_sent &&
	    (left >= prtd->pcm_count || prtd->drain == Q6APM_DRAIN_QUEUED)) {
		len = min_t(u64, left, prtd->pcm_count);
		if (prtd->drain == Q6APM_DRAIN_QUEUED && prtd->cstream->partial_drain &&
		    len == left)
			flags |= APM_LAST_BUFFER_FLAG;
		ret = q6apm_write_async(prtd->graph, len, 0, 0, flags);
		if (ret < 0)
			return ret;
		prtd->bytes_sent += len;
	}

	/* DRAIN may arrive after the final write or even its completion. */
	if (prtd->drain == Q6APM_DRAIN_QUEUED && prtd->bytes_sent == prtd->bytes_received) {
		ret = audioreach_shared_memory_send_eos(prtd->graph);
		if (ret < 0)
			return ret;
		prtd->drain = Q6APM_DRAIN_SENT;
	}
	return 0;
}

static void event_handler_compr(uint32_t opcode, uint32_t token,
				void *payload, void *priv)
{
	struct q6apm_dai_rtd *prtd = priv;
	u32 bytes;

	guard(mutex)(&prtd->lock);
	switch (opcode) {
	case APM_CLIENT_EVENT_CMD_EOS_DONE:
		if (prtd->drain == Q6APM_DRAIN_SENT) {
			prtd->drain = Q6APM_DRAIN_DONE;
			if (prtd->copied_total == prtd->bytes_sent)
				queue_work(system_dfl_wq, &prtd->drain_work);
		}
		break;
	case APM_CLIENT_EVENT_DATA_WRITE_DONE:
		bytes = token >> APM_WRITE_TOKEN_LEN_SHIFT;
		if (!bytes || (token & APM_WRITE_TOKEN_MASK) != prtd->compr_slot)
			break;
		if (prtd->discard_bytes) {
			if (bytes != prtd->discard_bytes)
				break;
			prtd->discard_bytes = 0;
		} else {
			if (prtd->copied_total >= prtd->bytes_sent ||
			    bytes != prtd->bytes_sent - prtd->copied_total)
				break;
			prtd->copied_total += bytes;
		}
		if (++prtd->compr_slot == prtd->periods)
			prtd->compr_slot = 0;
		snd_compr_fragment_elapsed(prtd->cstream);
		if (prtd->drain == Q6APM_DRAIN_DONE) {
			queue_work(system_dfl_wq, &prtd->drain_work);
			break;
		}
		if (prtd->state != Q6APM_STREAM_RUNNING)
			break;
		if (q6apm_compr_submit(prtd, 0) < 0) {
			prtd->state = Q6APM_STREAM_STOPPED;
			prtd->drain = Q6APM_DRAIN_FAILED;
			queue_work(system_dfl_wq, &prtd->drain_work);
		}
		break;
	default:
		break;
	}
}

static int q6apm_dai_prepare(struct snd_soc_component *component,
			     struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *soc_prtd = snd_soc_substream_to_rtd(substream);
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	struct audioreach_module_config cfg = {};
	struct device *dev = component->dev;
	struct q6apm_dai_data *pdata;
	int ret;

	pdata = snd_soc_component_get_drvdata(component);
	if (!pdata)
		return -EINVAL;

	if (!prtd || !prtd->graph) {
		dev_err(dev, "%s: private data null or audio client freed\n", __func__);
		return -EINVAL;
	}

	cfg.direction = substream->stream;
	cfg.sample_rate = runtime->rate;
	cfg.num_channels = runtime->channels;
	cfg.bit_width = prtd->bits_per_sample;
	cfg.bits_per_sample = snd_pcm_format_physical_width(runtime->format);
	cfg.fmt = SND_AUDIOCODEC_PCM;
	audioreach_set_default_channel_mapping(cfg.channel_map, runtime->channels);
	/* Keep codec-DMA input IDs instead of applying a quad speaker layout. */
	if (substream->stream == SNDRV_PCM_STREAM_CAPTURE && runtime->channels == 4 &&
	    of_machine_is_compatible("xiaomi,uke") && soc_prtd->dai_link->id == 2 &&
	    of_device_is_compatible(soc_prtd->card->dev->of_node,
				"xiaomi,uke-microphone-audio-card")) {
		cfg.channel_map[2] = PCM_CHANNEL_FC;
		cfg.channel_map[3] = PCM_CHANNEL_LS;
	}
	/* Keep .ack out while the previous graph and its buffers are replaced. */
	scoped_guard(pcm_stream_lock_irq, substream) {
		if (READ_ONCE(prtd->state) == Q6APM_STREAM_RUNNING)
			WRITE_ONCE(prtd->state, Q6APM_STREAM_STOPPED);
		/* The PCM core resets appl_ptr after a successful prepare. */
		prtd->queue_ptr = 0;
		WRITE_ONCE(prtd->capture_active, false);
	}
	if (prtd->defer_capture_reads)
		cancel_work_sync(&prtd->capture_start_work);
	if (READ_ONCE(prtd->state) != Q6APM_STREAM_IDLE) {
		/* clear the previous setup if any  */
		q6apm_graph_stop(prtd->graph);
		q6apm_free_fragments(prtd->graph, substream->stream);
	}

	prtd->last_pos_index = 0;
	prtd->pcm_count = snd_pcm_lib_period_bytes(substream);
	if (q6apm_is_graph_in_push_pull_mode(prtd->graph)) {
		if (prtd->pcm_size != prtd->push_pull_size) {
			ret = q6apm_push_pull_config(prtd->graph, prtd->phys, prtd->pos_phys,
						     prtd->pcm_size);
			if (ret < 0) {
				dev_err(dev, "Push/Pull config failed rc = %d\n", ret);
				return ret;
			}

			ret = q6apm_register_watermark_event(prtd->graph,
							     prtd->pcm_size / prtd->periods,
							     prtd->periods);
			if (ret < 0) {
				dev_err(dev, "WaterMark event config failed rc = %d\n", ret);
				return ret;
			}
			prtd->push_pull_size = prtd->pcm_size;
		}
	} else {
		ret = q6apm_alloc_fragments(prtd->graph, substream->stream, prtd->phys,
					(prtd->pcm_size / prtd->periods), prtd->periods);
		if (ret < 0) {
			dev_err(dev, "Audio Start: Buffer Allocation failed rc = %d\n",	ret);
			return ret;
		}

	}

	ret = q6apm_graph_media_format_pcm(prtd->graph, &cfg);
	if (ret < 0) {
		dev_err(dev, "%s: CMD Format block failed\n", __func__);
		return ret;
	}

	/* rate and channels are sent to audio driver */
	ret = q6apm_graph_media_format_shmem(prtd->graph, &cfg);
	if (ret < 0) {
		dev_err(dev, "Failed to set media format %d\n", ret);
		return ret;
	}

	ret = q6apm_graph_prepare(prtd->graph);
	if (ret) {
		dev_err(dev, "Failed to prepare Graph %d\n", ret);
		return ret;
	}

	ret = q6apm_graph_start(prtd->graph);
	if (ret) {
		dev_err(dev, "Failed to Start Graph %d\n", ret);
		return ret;
	}
	if (substream->stream == SNDRV_PCM_STREAM_CAPTURE &&
	    !prtd->defer_capture_reads &&
	    !q6apm_is_graph_in_push_pull_mode(prtd->graph)) {
		unsigned int i;

		for (i = 0; i < runtime->periods; i++)
			q6apm_read(prtd->graph);
	}

	scoped_guard(pcm_stream_lock_irq, substream)
		WRITE_ONCE(prtd->state, Q6APM_STREAM_RUNNING);

	return 0;
}

static int q6apm_dai_ack(struct snd_soc_component *component, struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	snd_pcm_sframes_t pending;
	int i, ret, avail_periods;

	if (substream->stream != SNDRV_PCM_STREAM_PLAYBACK ||
	    q6apm_is_graph_in_push_pull_mode(prtd->graph) ||
	    READ_ONCE(prtd->state) != Q6APM_STREAM_RUNNING)
		return 0;

	/* A drop before start can change the PCM state without a trigger. */
	switch (runtime->state) {
	case SNDRV_PCM_STATE_PREPARED:
	case SNDRV_PCM_STATE_RUNNING:
	case SNDRV_PCM_STATE_PAUSED:
	case SNDRV_PCM_STATE_DRAINING:
		break;
	default:
		return 0;
	}

	pending = runtime->control->appl_ptr - prtd->queue_ptr;
	if (pending < 0)
		pending += runtime->boundary;
	/* ALSA may rewind appl_ptr or move it during a PCM reset. */
	if (pending > snd_pcm_playback_hw_avail(runtime))
		return 0;

	avail_periods = min_t(snd_pcm_sframes_t, pending / runtime->period_size,
			      runtime->periods);
	for (i = 0; i < avail_periods; i++) {
		ret = q6apm_write_async(prtd->graph, prtd->pcm_count, 0, 0, NO_TIMESTAMP);
		if (ret < 0) {
			dev_err(component->dev, "Error queuing playback buffer %d\n", ret);
			return ret;
		}
		prtd->queue_ptr += runtime->period_size;
		if (prtd->queue_ptr >= runtime->boundary)
			prtd->queue_ptr -= runtime->boundary;
	}

	return 0;
}

static int q6apm_dai_trigger(struct snd_soc_component *component,
			     struct snd_pcm_substream *substream, int cmd)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	int ret = 0;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		if (prtd->defer_capture_reads) {
			guard(spinlock_irqsave)(&prtd->pcm_period_lock);
			if (!prtd->pcm_period_closed && !READ_ONCE(prtd->capture_active)) {
				WRITE_ONCE(prtd->capture_active, true);
				queue_work(system_dfl_wq, &prtd->capture_start_work);
			}
		}
		break;
	case SNDRV_PCM_TRIGGER_RESUME:
	case SNDRV_PCM_TRIGGER_PAUSE_RELEASE:
		break;
	case SNDRV_PCM_TRIGGER_STOP:
		/* TODO support be handled via SoftPause Module */
		WRITE_ONCE(prtd->capture_active, false);
		WRITE_ONCE(prtd->state, Q6APM_STREAM_STOPPED);
		prtd->queue_ptr = 0;
		prtd->last_pos_index = 0;
		break;
	case SNDRV_PCM_TRIGGER_SUSPEND:
	case SNDRV_PCM_TRIGGER_PAUSE_PUSH:
		break;
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}

static bool q6apm_registration_only(struct snd_soc_component *component)
{
	return of_machine_is_compatible("xiaomi,uke") &&
		of_property_read_bool(component->dev->of_node,
				      "xiaomi,registration-only");
}

#include "uke-speaker-surround-fe.h"

static int q6apm_dai_open(struct snd_soc_component *component,
			  struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct snd_soc_pcm_runtime *soc_prtd = snd_soc_substream_to_rtd(substream);
	struct snd_soc_dai *cpu_dai = snd_soc_rtd_to_cpu(soc_prtd, 0);
	struct device *dev = component->dev;
	struct q6apm_dai_data *pdata;
	struct q6apm_dai_rtd *prtd;
	int graph_id, ret;

	/* ASoC component open precedes machine startup; refuse before DSP/DMA. */
	if (q6apm_registration_only(component))
		return -EACCES;

	graph_id = cpu_dai->driver->id;

	pdata = snd_soc_component_get_drvdata(component);
	if (!pdata) {
		dev_err(dev, "Drv data not found ..\n");
		return -EINVAL;
	}

	prtd = kzalloc_obj(*prtd);
	if (prtd == NULL)
		return -ENOMEM;

	mutex_init(&prtd->lock);
	spin_lock_init(&prtd->pcm_period_lock);
	INIT_WORK(&prtd->pcm_period_work, q6apm_pcm_period_work);
	prtd->substream = substream;
	prtd->graph = q6apm_graph_open(dev, event_handler, prtd, graph_id, substream->stream);
	if (IS_ERR(prtd->graph)) {
		dev_err(dev, "%s: Could not allocate memory\n", __func__);
		ret = PTR_ERR(prtd->graph);
		goto err;
	}

	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK)
		runtime->hw = q6apm_dai_hardware_playback;
	else if (substream->stream == SNDRV_PCM_STREAM_CAPTURE) {
		runtime->hw = q6apm_dai_hardware_capture;
		/* Match the restricted mono frontend without relaxing other cards. */
		if (of_machine_is_compatible("xiaomi,uke") && graph_id == 2 &&
		    of_device_is_compatible(soc_prtd->card->dev->of_node,
					"xiaomi,uke-microphone-audio-card")) {
			runtime->hw.channels_min = 1;
			if (!q6apm_is_graph_in_push_pull_mode(prtd->graph)) {
				prtd->defer_capture_reads = true;
				INIT_WORK(&prtd->capture_start_work, q6apm_pcm_capture_start_work);
			}
		}
	}

	if (graph_id == 0 && substream->stream == SNDRV_PCM_STREAM_PLAYBACK &&
	    of_machine_is_compatible("xiaomi,uke") && cpu_dai->driver->name &&
	    !strcmp(cpu_dai->driver->name, "MultiMedia1 Playback")) {
		static const unsigned int channels[] = { 2, 6, 8 };
		static const struct snd_pcm_hw_constraint_list dp = {
			.count = ARRAY_SIZE(channels),
			.list = channels,
		};

		ret = snd_pcm_hw_constraint_list(runtime, 0, SNDRV_PCM_HW_PARAM_CHANNELS, &dp);
		if (ret < 0)
			goto err;
	}

	ret = uke_surround_fe_open(substream, graph_id);
	if (ret < 0)
		goto err;

	/* Ensure that buffer size is a multiple of period size */
	ret = snd_pcm_hw_constraint_integer(runtime, SNDRV_PCM_HW_PARAM_PERIODS);
	if (ret < 0) {
		dev_err(dev, "snd_pcm_hw_constraint_integer failed\n");
		goto err;
	}

	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		ret = snd_pcm_hw_constraint_minmax(runtime, SNDRV_PCM_HW_PARAM_BUFFER_BYTES,
						   BUFFER_BYTES_MIN, BUFFER_BYTES_MAX);
		if (ret < 0) {
			dev_err(dev, "constraint for buffer bytes min max ret = %d\n", ret);
			goto err;
		}
	}

	/* setup 10ms latency to accommodate DSP restrictions */
	ret = snd_pcm_hw_constraint_step(runtime, 0, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, 480);
	if (ret < 0) {
		dev_err(dev, "constraint for period bytes step ret = %d\n", ret);
		goto err;
	}

	ret = snd_pcm_hw_constraint_step(runtime, 0, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, 480);
	if (ret < 0) {
		dev_err(dev, "constraint for buffer bytes step ret = %d\n", ret);
		goto err;
	}

	runtime->private_data = prtd;
	runtime->dma_bytes = BUFFER_BYTES_MAX;
	if (pdata->sid < 0)
		prtd->phys = substream->dma_buffer.addr;
	else
		prtd->phys = substream->dma_buffer.addr | (pdata->sid << 32);

	if (q6apm_is_graph_in_push_pull_mode(prtd->graph)) {
		void *pos_buffer;

		prtd->pos_phys = prtd->phys + BUFFER_BYTES_MAX;
		pos_buffer = (void *)(substream->dma_buffer.area + BUFFER_BYTES_MAX);
		prtd->pos_buffer = (struct sh_mem_pull_push_mode_position_buffer *)(pos_buffer);
	}

	return 0;
err:
	q6apm_pcm_period_quiesce(prtd);
	if (!IS_ERR_OR_NULL(prtd->graph))
		q6apm_graph_close(prtd->graph);
	kfree(prtd);

	return ret;
}

static int q6apm_dai_close(struct snd_soc_component *component,
			   struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;

	q6apm_pcm_period_quiesce(prtd);

	if (READ_ONCE(prtd->state) != Q6APM_STREAM_IDLE) {
		/* only stop graph that is started */
		q6apm_graph_stop(prtd->graph);
		q6apm_free_fragments(prtd->graph, substream->stream);
	}

	q6apm_graph_close(prtd->graph);
	prtd->graph = NULL;
	kfree(prtd);
	runtime->private_data = NULL;

	return 0;
}

static snd_pcm_uframes_t q6apm_dai_pointer(struct snd_soc_component *component,
					   struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	snd_pcm_uframes_t ptr;

	if (q6apm_is_graph_in_push_pull_mode(prtd->graph)) {
		int retries = 10;
		uint32_t index, fc1, fc2;

		/* index is valid if frame_counter does not change while reading. */
		do {
			fc1 = READ_ONCE(prtd->pos_buffer->frame_counter);
			index = READ_ONCE(prtd->pos_buffer->index);
			fc2 = READ_ONCE(prtd->pos_buffer->frame_counter);
		} while (fc1 != fc2 && --retries);

		if (fc1 != fc2)
			index = prtd->last_pos_index;
		else
			prtd->last_pos_index = index;

		ptr = bytes_to_frames(runtime, index);
		return ptr;
	}
	/*
	 * The hw pointer counts the period buffers the DSP has returned in
	 * this lap, 1..periods. A full lap is the start of the ring again:
	 * report 0 rather than one frame less, so that the position of a
	 * drained buffer reaches appl_ptr and ALSA sees the underrun.
	 */
	ptr = q6apm_get_hw_pointer(prtd->graph, substream->stream) % runtime->periods;

	return ptr * runtime->period_size;
}

static int q6apm_dai_hw_params(struct snd_soc_component *component,
			       struct snd_pcm_substream *substream,
			       struct snd_pcm_hw_params *params)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;

	prtd->pcm_size = params_buffer_bytes(params);
	prtd->periods = params_periods(params);

	switch (params_format(params)) {
	case SNDRV_PCM_FORMAT_S16_LE:
		prtd->bits_per_sample = 16;
		break;
	case SNDRV_PCM_FORMAT_S24_LE:
		prtd->bits_per_sample = 24;
		break;
	case SNDRV_PCM_FORMAT_S32_LE:
		if (substream->stream != SNDRV_PCM_STREAM_PLAYBACK ||
		    !(runtime->hw.formats & SNDRV_PCM_FMTBIT_S32_LE))
			return -EINVAL;
		prtd->bits_per_sample = 32;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int q6apm_dai_memory_map(struct snd_soc_component *component,
				struct snd_pcm_substream *substream,
				int graph_id, bool is_push_pull)
{
	struct q6apm_dai_data *pdata;
	struct device *dev = component->dev;
	phys_addr_t phys;
	int ret;

	pdata = snd_soc_component_get_drvdata(component);
	if (!pdata) {
		dev_err(component->dev, "Drv data not found ..\n");
		return -EINVAL;
	}

	if (pdata->sid < 0)
		phys = substream->dma_buffer.addr;
	else
		phys = substream->dma_buffer.addr | (pdata->sid << 32);

	ret = q6apm_map_memory_fixed_region(dev, graph_id, phys, BUFFER_BYTES_MAX);
	if (ret < 0)
		dev_err(dev, "Audio Start: Buffer Allocation failed rc = %d\n",	ret);

	if (is_push_pull) {
		if (pdata->sid < 0)
			phys = substream->dma_buffer.addr + BUFFER_BYTES_MAX;
		else
			phys = (substream->dma_buffer.addr + BUFFER_BYTES_MAX) | (pdata->sid << 32);

		ret = q6apm_map_pos_buffer(dev, graph_id, phys, POS_BUFFER_BYTES);
		if (ret < 0)
			dev_err(dev, "Audio Start: Buffer Allocation failed rc = %d\n",	ret);
	} else {

	}

	return ret;
}

static int q6apm_dai_pcm_new(struct snd_soc_component *component, struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_dai *cpu_dai = snd_soc_rtd_to_cpu(rtd, 0);
	struct snd_pcm *pcm = rtd->pcm;
	/*
	 * Allocate one extra page as a workaround for a DSP bug where 32-bit
	 * address arithmetic can overflow when the buffer is placed near the
	 * end of the addressable range.
	 */
	int size = BUFFER_BYTES_MAX + PAGE_SIZE;
	int graph_id, ret;
	bool is_push_pull;
	struct snd_pcm_substream *substream = NULL;

	if (q6apm_registration_only(component))
		return 0;

	graph_id = cpu_dai->driver->id;

	/* Note: DSP backend dais are uni-directional ONLY(either playback or capture) */
	if (pcm->streams[SNDRV_PCM_STREAM_PLAYBACK].substream)
		substream = pcm->streams[SNDRV_PCM_STREAM_PLAYBACK].substream;
	else  if (pcm->streams[SNDRV_PCM_STREAM_CAPTURE].substream)
		substream = pcm->streams[SNDRV_PCM_STREAM_CAPTURE].substream;


	if (substream) {
		is_push_pull = q6apm_is_graph_in_push_pull_mode_from_id(component->dev,
									graph_id,
									substream->stream);
		if (is_push_pull)
			size += POS_BUFFER_BYTES;

		ret = snd_pcm_set_fixed_buffer_all(pcm, SNDRV_DMA_TYPE_DEV, component->dev, size);
		if (ret)
			return ret;

		ret = q6apm_dai_memory_map(component, substream, graph_id, is_push_pull);
		if (ret)
			return ret;
	}

	return uke_surround_fe_chmap(pcm, graph_id);
}

static void q6apm_dai_memory_unmap(struct snd_soc_component *component,
				   struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *soc_prtd;
	struct snd_soc_dai *cpu_dai;
	int graph_id;

	soc_prtd = snd_soc_substream_to_rtd(substream);
	if (!soc_prtd)
		return;

	cpu_dai = snd_soc_rtd_to_cpu(soc_prtd, 0);
	if (!cpu_dai)
		return;

	graph_id = cpu_dai->driver->id;
	q6apm_unmap_memory_fixed_region(component->dev, graph_id);

	if (q6apm_is_graph_in_push_pull_mode_from_id(component->dev, graph_id, substream->stream))
		q6apm_unmap_pos_buffer(component->dev, graph_id);
}

static void q6apm_dai_pcm_free(struct snd_soc_component *component, struct snd_pcm *pcm)
{
	struct snd_pcm_substream *substream;

	if (q6apm_registration_only(component))
		return;

	substream = pcm->streams[SNDRV_PCM_STREAM_CAPTURE].substream;
	if (substream)
		q6apm_dai_memory_unmap(component, substream);

	substream = pcm->streams[SNDRV_PCM_STREAM_PLAYBACK].substream;
	if (substream)
		q6apm_dai_memory_unmap(component, substream);
}

static int q6apm_dai_compr_open(struct snd_soc_component *component,
				struct snd_compr_stream *stream)
{
	struct snd_soc_pcm_runtime *rtd = stream->private_data;
	struct snd_soc_dai *cpu_dai = snd_soc_rtd_to_cpu(rtd, 0);
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd;
	struct q6apm_dai_data *pdata;
	struct device *dev = component->dev;
	int ret, size;
	int graph_id;

	if (q6apm_registration_only(component))
		return -EACCES;

	graph_id = cpu_dai->driver->id;
	pdata = snd_soc_component_get_drvdata(component);
	if (!pdata)
		return -EINVAL;

	prtd = kzalloc_obj(*prtd);
	if (prtd == NULL)
		return -ENOMEM;

	prtd->cstream = stream;
	mutex_init(&prtd->lock);
	INIT_WORK(&prtd->drain_work, q6apm_compr_drain_work);

	size = COMPR_PLAYBACK_MAX_FRAGMENT_SIZE * COMPR_PLAYBACK_MAX_NUM_FRAGMENTS;
	ret = snd_dma_alloc_pages(SNDRV_DMA_TYPE_DEV, dev, size, &prtd->dma_buffer);
	if (ret)
		goto free_rtd;

	if (pdata->sid < 0)
		prtd->phys = prtd->dma_buffer.addr;
	else
		prtd->phys = prtd->dma_buffer.addr | (pdata->sid << 32);

	prtd->graph = q6apm_graph_open(dev, event_handler_compr, prtd, graph_id,
					SNDRV_PCM_STREAM_PLAYBACK);
	if (IS_ERR(prtd->graph)) {
		ret = PTR_ERR(prtd->graph);
		goto free_dma;
	}

	ret = q6apm_enable_compress_module(dev, prtd->graph, true);
	if (ret)
		goto close_graph;

	runtime->private_data = prtd;
	snd_compr_set_runtime_buffer(stream, &prtd->dma_buffer);
	return 0;

close_graph:
	q6apm_graph_close(prtd->graph);
free_dma:
	snd_dma_free_pages(&prtd->dma_buffer);
free_rtd:
	kfree(prtd);
	return ret;
}

static int q6apm_dai_compr_free(struct snd_soc_component *component,
				struct snd_compr_stream *stream)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;

	q6apm_graph_stop(prtd->graph);
	q6apm_free_fragments(prtd->graph, SNDRV_PCM_STREAM_PLAYBACK);
	q6apm_unmap_memory_fixed_region(component->dev, prtd->graph->id);
	q6apm_graph_close(prtd->graph);
	cancel_work_sync(&prtd->drain_work);
	snd_dma_free_pages(&prtd->dma_buffer);
	prtd->graph = NULL;
	kfree(prtd);
	runtime->private_data = NULL;

	return 0;
}

static int q6apm_dai_compr_get_caps(struct snd_soc_component *component,
				    struct snd_compr_stream *stream,
				    struct snd_compr_caps *caps)
{
	caps->direction = SND_COMPRESS_PLAYBACK;
	caps->min_fragment_size = COMPR_PLAYBACK_MIN_FRAGMENT_SIZE;
	caps->max_fragment_size = COMPR_PLAYBACK_MAX_FRAGMENT_SIZE;
	caps->min_fragments = COMPR_PLAYBACK_MIN_NUM_FRAGMENTS;
	caps->max_fragments = COMPR_PLAYBACK_MAX_NUM_FRAGMENTS;
	caps->num_codecs = 4;
	caps->codecs[0] = SND_AUDIOCODEC_MP3;
	caps->codecs[1] = SND_AUDIOCODEC_AAC;
	caps->codecs[2] = SND_AUDIOCODEC_FLAC;
	caps->codecs[3] = SND_AUDIOCODEC_OPUS_RAW;
	if (of_machine_is_compatible("xiaomi,uke")) {
		caps->codecs[caps->num_codecs++] = SND_AUDIOCODEC_ALAC;
		caps->codecs[caps->num_codecs++] = SND_AUDIOCODEC_APE;
		caps->codecs[caps->num_codecs++] = SND_AUDIOCODEC_VORBIS;
	}

	return 0;
}

static int q6apm_dai_compr_get_codec_caps(struct snd_soc_component *component,
					  struct snd_compr_stream *stream,
					  struct snd_compr_codec_caps *codec)
{
	if (of_machine_is_compatible("xiaomi,uke") &&
	    (codec->codec == SND_AUDIOCODEC_AAC || codec->codec == SND_AUDIOCODEC_FLAC ||
	     codec->codec == SND_AUDIOCODEC_ALAC || codec->codec == SND_AUDIOCODEC_APE ||
	     codec->codec == SND_AUDIOCODEC_VORBIS)) {
		struct snd_codec_desc *desc = &codec->descriptor[0];

		memset(desc, 0, sizeof(*desc));
		codec->num_descriptors = 1;
		desc->max_ch = 2;
		desc->num_sample_rates = 1;
		desc->sample_rates[0] = 48000;
		if (codec->codec == SND_AUDIOCODEC_AAC) {
			desc->profiles = SND_AUDIOPROFILE_AAC;
			desc->modes = SND_AUDIOMODE_AAC_LC | SND_AUDIOMODE_AAC_HE;
			desc->formats = SND_AUDIOSTREAMFORMAT_MP4ADTS |
					SND_AUDIOSTREAMFORMAT_MP2ADTS;
		} else if (codec->codec == SND_AUDIOCODEC_VORBIS) {
			desc->profiles = SND_AUDIOPROFILE_VORBIS;
			desc->modes = SND_AUDIOMODE_VORBIS;
			desc->formats = 1; /* AudioReach length-prefixed packets */
		} else if (codec->codec == SND_AUDIOCODEC_FLAC) {
			desc->profiles = SND_AUDIOPROFILE_FLAC;
			desc->formats = SND_AUDIOSTREAMFORMAT_FLAC;
		}
		return 0;
	}

	switch (codec->codec) {
	case SND_AUDIOCODEC_MP3:
		*codec = q6apm_compr_caps;
		break;
	default:
		break;
	}

	return 0;
}

static int q6apm_dai_compr_pointer(struct snd_soc_component *component,
				   struct snd_compr_stream *stream,
				   struct snd_compr_tstamp64 *tstamp)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;

	guard(mutex)(&prtd->lock);
	tstamp->copied_total = prtd->copied_total;
	tstamp->byte_offset = prtd->compr_slot * prtd->pcm_count;

	return 0;
}

static int q6apm_dai_compr_trigger(struct snd_soc_component *component,
				   struct snd_compr_stream *stream, int cmd)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	int ret;

	guard(mutex)(&prtd->lock);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
	case SNDRV_PCM_TRIGGER_PAUSE_RELEASE:
		ret = q6apm_compr_submit(prtd, NO_TIMESTAMP);
		if (ret < 0)
			return ret;
		prtd->state = Q6APM_STREAM_RUNNING;
		break;
	case SNDRV_PCM_TRIGGER_STOP:
		/* ALSA resets its counters. The DSP still owns any pending slot. */
		if (prtd->bytes_sent > prtd->copied_total)
			prtd->discard_bytes = prtd->bytes_sent - prtd->copied_total;
		prtd->bytes_received = 0;
		prtd->bytes_sent = 0;
		prtd->copied_total = 0;
		prtd->next_track = false;
		prtd->drain = Q6APM_DRAIN_IDLE;
		fallthrough;
	case SNDRV_PCM_TRIGGER_SUSPEND:
	case SNDRV_PCM_TRIGGER_PAUSE_PUSH:
		prtd->state = Q6APM_STREAM_STOPPED;
		break;
	case SND_COMPR_TRIGGER_NEXT_TRACK:
		prtd->next_track = true;
		break;
	case SND_COMPR_TRIGGER_DRAIN:
	case SND_COMPR_TRIGGER_PARTIAL_DRAIN:
		if (prtd->drain != Q6APM_DRAIN_IDLE)
			return -EBUSY;
		prtd->drain = Q6APM_DRAIN_QUEUED;
		ret = q6apm_compr_submit(prtd, 0);
		if (ret < 0) {
			prtd->drain = Q6APM_DRAIN_IDLE;
			stream->partial_drain = false;
			return ret;
		}
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int q6apm_dai_compr_ack(struct snd_soc_component *component, struct snd_compr_stream *stream,
			size_t count)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;

	guard(mutex)(&prtd->lock);
	prtd->bytes_received += count;

	return count;
}

/* PipeWire can leave mode and format unset for a complete stream. */
static bool uke_compr_valid(const struct snd_codec *c)
{
	const struct snd_dec_flac *flac = &c->options.flac_d;
	const struct snd_dec_alac *alac = &c->options.alac_d;
	const struct snd_dec_ape *ape = &c->options.ape_d;

	if (c->id == SND_AUDIOCODEC_APE || c->id == SND_AUDIOCODEC_ALAC ||
	    c->id == SND_AUDIOCODEC_VORBIS) {
		if (c->ch_in != 2 || c->ch_out != 2 || c->sample_rate != 48000 ||
		    c->pcm_format)
			return false;
		if (c->id == SND_AUDIOCODEC_VORBIS)
			return c->format == 1 && c->profile == SND_AUDIOPROFILE_VORBIS &&
			       c->ch_mode == SND_AUDIOMODE_VORBIS;
		if (c->format || c->ch_mode || c->profile)
			return false;
		if (c->id == SND_AUDIOCODEC_ALAC)
			return alac->frame_length == 4096 && !alac->compatible_version &&
			       alac->pb == 40 && alac->mb == 10 && alac->kb == 14 &&
			       alac->max_run == 255;
		return !ape->compatible_version && !ape->format_flags &&
		       ape->compression_level >= 1000 && ape->compression_level <= 5000 &&
		       !(ape->compression_level % 1000) && ape->total_frames &&
		       ape->blocks_per_frame && ape->final_frame_blocks &&
		       ape->final_frame_blocks <= ape->blocks_per_frame &&
		       ape->seek_table_present <= 1;
	}

	if (c->id != SND_AUDIOCODEC_AAC && c->id != SND_AUDIOCODEC_FLAC)
		return true;
	if (c->ch_in != 2 || c->ch_out != 2 ||
	    c->sample_rate != 48000)
		return false;

	if (c->id == SND_AUDIOCODEC_AAC)
		return (!c->format || c->format == SND_AUDIOSTREAMFORMAT_MP2ADTS ||
			c->format == SND_AUDIOSTREAMFORMAT_MP4ADTS) &&
		       (!c->ch_mode || c->ch_mode == SND_AUDIOMODE_AAC_LC ||
			c->ch_mode == SND_AUDIOMODE_AAC_HE);

	return (!c->format || c->format == SND_AUDIOSTREAMFORMAT_FLAC) &&
	       (!flac->sample_size || flac->sample_size == 16 || flac->sample_size == 24) &&
	       flac->min_blk_size >= 16 && flac->min_blk_size <= flac->max_blk_size &&
	       (!flac->max_frame_size || flac->min_frame_size <= flac->max_frame_size);
}

static int q6apm_dai_compr_set_params(struct snd_soc_component *component,
				      struct snd_compr_stream *stream,
				      struct snd_compr_params *params)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	struct q6apm_dai_data *pdata;
	struct audioreach_module_config cfg = {};
	struct snd_codec *codec = &params->codec;
	int dir = stream->direction;
	int ret;

	pdata = snd_soc_component_get_drvdata(component);
	if (!pdata)
		return -EINVAL;

	if (of_machine_is_compatible("xiaomi,uke") &&
	    (!uke_compr_valid(codec) ||
	     (prtd->next_track && prtd->codec.id != codec->id)))
		return -EINVAL;

	if (runtime->buffer_size > prtd->dma_buffer.bytes)
		return -EINVAL;

	if (!runtime->fragment_size || !runtime->fragments ||
	    runtime->fragments > prtd->dma_buffer.bytes / runtime->fragment_size)
		return -EINVAL;

	prtd->periods = runtime->fragments;
	prtd->pcm_count = runtime->fragment_size;
	prtd->pcm_size = runtime->fragments * runtime->fragment_size;
	prtd->bits_per_sample = 16;

	if (prtd->next_track != true) {
		memcpy(&prtd->codec, codec, sizeof(*codec));

		ret = q6apm_set_real_module_id(component->dev, prtd->graph, codec->id);
		if (ret)
			return ret;

		cfg.direction = dir;
		cfg.sample_rate = codec->sample_rate;
		cfg.num_channels = 2;
		cfg.bit_width = prtd->bits_per_sample;
		cfg.fmt = codec->id;
		audioreach_set_default_channel_mapping(cfg.channel_map,
						       cfg.num_channels);
		memcpy(&cfg.codec, codec, sizeof(*codec));

		ret = q6apm_graph_media_format_shmem(prtd->graph, &cfg);
		if (ret < 0)
			return ret;

		ret = q6apm_graph_media_format_pcm(prtd->graph, &cfg);
		if (ret)
			return ret;

		ret = q6apm_alloc_fragments(prtd->graph, SNDRV_PCM_STREAM_PLAYBACK,
					prtd->phys, (prtd->pcm_size / prtd->periods),
					prtd->periods);
		if (ret < 0)
			return ret;

		/* Compressed streams allocate their ring on open. Unlike PCM,
		 * they have no fixed DSP mapping from PCM construction. */
		ret = q6apm_map_memory_fixed_region(component->dev, prtd->graph->id,
						    prtd->phys, prtd->pcm_size);
		if (ret < 0)
			goto free_fragments;
		if (!READ_ONCE(prtd->graph->info->mem_map_handle)) {
			ret = -EIO;
			goto free_fragments;
		}

		ret = q6apm_graph_prepare(prtd->graph);
		if (ret)
			goto unmap_ring;

		ret = q6apm_graph_start(prtd->graph);
		if (ret) {
			q6apm_graph_stop(prtd->graph);
			goto unmap_ring;
		}

		/* ALSA can prefill the ring before triggering playback. */
		scoped_guard(mutex, &prtd->lock)
			prtd->state = Q6APM_STREAM_STOPPED;
	} else {
		cfg.direction = dir;
		cfg.sample_rate = codec->sample_rate;
		cfg.num_channels = 2;
		cfg.bit_width = prtd->bits_per_sample;
		cfg.fmt = codec->id;
		memcpy(&cfg.codec, codec, sizeof(*codec));

		ret = audioreach_compr_set_param(prtd->graph,  &cfg);
		if (ret < 0)
			return ret;
	}

	return 0;

unmap_ring:
	q6apm_unmap_memory_fixed_region(component->dev, prtd->graph->id);
free_fragments:
	q6apm_free_fragments(prtd->graph, SNDRV_PCM_STREAM_PLAYBACK);
	return ret;
}

static int q6apm_dai_compr_set_metadata(struct snd_soc_component *component,
					struct snd_compr_stream *stream,
					struct snd_compr_metadata *metadata)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	int ret = 0;

	switch (metadata->key) {
	case SNDRV_COMPRESS_ENCODER_PADDING:
		q6apm_remove_trailing_silence(component->dev, prtd->graph,
					      metadata->value[0]);
		break;
	case SNDRV_COMPRESS_ENCODER_DELAY:
		q6apm_remove_initial_silence(component->dev, prtd->graph,
					     metadata->value[0]);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}

static int q6apm_dai_compr_mmap(struct snd_soc_component *component,
				struct snd_compr_stream *stream,
				struct vm_area_struct *vma)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	struct device *dev = component->dev;

	return dma_mmap_coherent(dev, vma, prtd->dma_buffer.area, prtd->dma_buffer.addr,
				 prtd->dma_buffer.bytes);
}

/*
 * ALSA serializes writers. A full completion during usercopy advances
 * the slot by exactly the number of bytes removed from the queue.
 */
static int q6apm_compr_write_position(struct q6apm_dai_rtd *prtd, size_t count,
				      u32 *offset)
{
	u64 queued;

	guard(mutex)(&prtd->lock);
	if (prtd->drain == Q6APM_DRAIN_FAILED)
		return -EPIPE;
	if (prtd->drain != Q6APM_DRAIN_IDLE)
		return -EBUSY;
	/* STOP or a failed EOS may have left a slot in flight. */
	if (prtd->discard_bytes || (prtd->bytes_sent != prtd->copied_total &&
	    prtd->bytes_sent - prtd->copied_total != prtd->pcm_count))
		return -EAGAIN;

	queued = prtd->bytes_received - prtd->copied_total;
	if (queued > prtd->pcm_size || count > prtd->pcm_size - queued)
		return -EINVAL;

	*offset = prtd->compr_slot * prtd->pcm_count + queued;
	if (*offset >= prtd->pcm_size)
		*offset -= prtd->pcm_size;
	return 0;
}

static int q6apm_compr_copy(struct snd_soc_component *component,
			    struct snd_compr_stream *stream, char __user *buf,
			    size_t count)
{
	struct snd_compr_runtime *runtime = stream->runtime;
	struct q6apm_dai_rtd *prtd = runtime->private_data;
	u32 app_pointer;
	void *dstn;
	size_t copy;
	int ret;

	if (!count)
		return 0;
	ret = q6apm_compr_write_position(prtd, count, &app_pointer);
	if (ret)
		return ret;
	dstn = prtd->dma_buffer.area + app_pointer;

	if (count < prtd->pcm_size - app_pointer) {
		if (copy_from_user(dstn, buf, count))
			return -EFAULT;
	} else {
		copy = prtd->pcm_size - app_pointer;
		if (copy_from_user(dstn, buf, copy))
			return -EFAULT;
		if (copy_from_user(prtd->dma_buffer.area, buf + copy, count - copy))
			return -EFAULT;
	}

	guard(mutex)(&prtd->lock);
	if (prtd->drain == Q6APM_DRAIN_FAILED)
		return -EPIPE;

	prtd->bytes_received += count;
	if (prtd->state == Q6APM_STREAM_RUNNING) {
		ret = q6apm_compr_submit(prtd, 0);
		if (ret < 0) {
			prtd->bytes_received -= count;
			return ret;
		}
	}
	prtd->next_track = false;
	return count;
}

static const struct snd_compress_ops q6apm_dai_compress_ops = {
	.open		= q6apm_dai_compr_open,
	.free		= q6apm_dai_compr_free,
	.get_caps	= q6apm_dai_compr_get_caps,
	.get_codec_caps	= q6apm_dai_compr_get_codec_caps,
	.pointer	= q6apm_dai_compr_pointer,
	.trigger	= q6apm_dai_compr_trigger,
	.ack		= q6apm_dai_compr_ack,
	.set_params	= q6apm_dai_compr_set_params,
	.set_metadata	= q6apm_dai_compr_set_metadata,
	.mmap		= q6apm_dai_compr_mmap,
	.copy		= q6apm_compr_copy,
};

static const struct snd_soc_component_driver q6apm_fe_dai_component = {
	.name		= DRV_NAME,
	.open		= q6apm_dai_open,
	.close		= q6apm_dai_close,
	.prepare	= q6apm_dai_prepare,
	.pcm_new	= q6apm_dai_pcm_new,
	.pcm_free	= q6apm_dai_pcm_free,
	.hw_params	= q6apm_dai_hw_params,
	.pointer	= q6apm_dai_pointer,
	.trigger	= q6apm_dai_trigger,
	.ack		= q6apm_dai_ack,
	.compress_ops	= &q6apm_dai_compress_ops,
	.use_dai_pcm_id = true,
	.remove_order   = SND_SOC_COMP_ORDER_EARLY,
};

static int q6apm_hdmi_dma_ready(struct device *dev)
{
	struct iommu_domain *domain;

	if (!of_property_read_bool(dev->of_node, "xiaomi,hdmi-only"))
		return 0;
	if (!of_machine_is_compatible("xiaomi,uke"))
		return -ENODEV;
	domain = iommu_get_domain_for_dev(dev);
	if (!domain)
		return -EPROBE_DEFER;
	return iommu_is_dma_domain(domain) ? 0 : -EINVAL;
}

static int q6apm_dai_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *node = dev->of_node;
	struct q6apm_dai_data *pdata;
	struct of_phandle_args args;
	int rc;

	/* PCM construction maps DSP buffers before the first stream open. */
	rc = q6apm_hdmi_dma_ready(dev);
	if (rc)
		return dev_err_probe(dev, rc, "HDMI frontend requires its DMA domain\n");

	pdata = devm_kzalloc(dev, sizeof(*pdata), GFP_KERNEL);
	if (!pdata)
		return -ENOMEM;

	rc = of_parse_phandle_with_fixed_args(node, "iommus", 1, 0, &args);
	if (rc < 0)
		pdata->sid = -1;
	else
		pdata->sid = args.args[0] & SID_MASK_DEFAULT;

	dev_set_drvdata(dev, pdata);

	return devm_snd_soc_register_component(dev, &q6apm_fe_dai_component, NULL, 0);
}

#ifdef CONFIG_OF
static const struct of_device_id q6apm_dai_device_id[] = {
	{ .compatible = "qcom,q6apm-dais" },
	{},
};
MODULE_DEVICE_TABLE(of, q6apm_dai_device_id);
#endif

static struct platform_driver q6apm_dai_platform_driver = {
	.driver = {
		.name = "q6apm-dai",
		.of_match_table = of_match_ptr(q6apm_dai_device_id),
	},
	.probe = q6apm_dai_probe,
};
module_platform_driver(q6apm_dai_platform_driver);

MODULE_DESCRIPTION("Q6APM dai driver");
MODULE_LICENSE("GPL");
