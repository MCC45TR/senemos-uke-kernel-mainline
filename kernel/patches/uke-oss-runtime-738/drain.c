// SPDX-License-Identifier: GPL-2.0-only
/* Replay Q6APM compressed commands with an in-memory DSP and ALSA lock. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define APM_WRITE_TOKEN_LEN_SHIFT 8
#define APM_LAST_BUFFER_FLAG (1U << 30)
#define NO_TIMESTAMP 0xff00
enum {
	SNDRV_PCM_TRIGGER_START, SNDRV_PCM_TRIGGER_RESUME, SNDRV_PCM_TRIGGER_PAUSE_RELEASE,
	SNDRV_PCM_TRIGGER_STOP, SNDRV_PCM_TRIGGER_SUSPEND, SNDRV_PCM_TRIGGER_PAUSE_PUSH,
	SND_COMPR_TRIGGER_NEXT_TRACK, SND_COMPR_TRIGGER_DRAIN, SND_COMPR_TRIGGER_PARTIAL_DRAIN,
	APM_CLIENT_EVENT_CMD_EOS_DONE, APM_CLIENT_EVENT_DATA_WRITE_DONE,
	Q6APM_STREAM_STOPPED, Q6APM_STREAM_RUNNING,
	SNDRV_PCM_STATE_SETUP, SNDRV_PCM_STATE_RUNNING, SNDRV_PCM_STATE_DRAINING,
	SNDRV_PCM_STATE_XRUN
};
struct mutex { bool held; };
struct work_struct { bool queued; };
struct snd_soc_component { int unused; };
struct snd_compr_runtime { void *private_data; int state; };
struct device { struct mutex lock; };
struct snd_compr_stream {
	struct device *device;
	struct snd_compr_runtime *runtime;
	bool partial_drain;
};
struct q6apm_graph {
	int writes, eos, write_error, eos_error;
	u32 bytes, flags, last;
};
#include "drain-state.h"
struct q6apm_dai_rtd {
	struct snd_compr_stream *cstream;
	struct q6apm_graph *graph;
	struct mutex lock;
	bool next_track;
	struct work_struct drain_work;
	enum q6apm_drain_state drain;
	int state;
	u64 bytes_sent, bytes_received, copied_total;
	u32 pcm_count, pcm_size;
	struct { void *area; } dma_buffer;
};

#define fallthrough __attribute__((fallthrough))
#define __user
#define ALIGN(v, a) (((v) + (a) - 1) & ~((u64)(a) - 1))
#define do_div(v, b) ({ u32 r = (v) % (b); (v) /= (b); r; })
#define copy_from_user(d, s, n) (memcpy(d, s, n), 0)
#define system_dfl_wq NULL

static struct mutex *held[2];
static int locks, notifications, wakes;

static struct mutex *take(struct mutex *m)
{
	assert(locks < 2 && !m->held);
	m->held = true;
	held[locks++] = m;
	return m;
}

static void drop(struct mutex **m)
{
	assert(locks > 0 && *m == held[--locks]);
	(*m)->held = false;
}

#define CONCAT2(a, b) a##b
#define CONCAT(a, b) CONCAT2(a, b)
#define guard(kind) struct mutex *CONCAT(l_, __LINE__) __attribute__((cleanup(drop))) = take

static int q6apm_write_async(struct q6apm_graph *g, u32 len, u32 msw, u32 lsw, u32 flags)
{
	assert(locks && len && !msw && !lsw);
	if (g->write_error)
		return g->write_error;
	g->writes++;
	g->bytes += len;
	g->flags = flags;
	g->last = len;
	return 24;
}

static int audioreach_shared_memory_send_eos(struct q6apm_graph *g)
{
	assert(locks);
	if (g->eos_error)
		return g->eos_error;
	g->eos++;
	return 16;
}

static void snd_compr_fragment_elapsed(struct snd_compr_stream *s)
{
	assert(s && locks);
	wakes++;
}

static void snd_compr_drain_notify(struct snd_compr_stream *s)
{
	assert(locks == 2 && held[0] == &s->device->lock);
	assert(s->runtime->state == SNDRV_PCM_STATE_DRAINING);
	s->runtime->state = s->partial_drain ? SNDRV_PCM_STATE_RUNNING : SNDRV_PCM_STATE_SETUP;
	s->partial_drain = false;
	notifications++;
}

static void queue_work(void *queue, struct work_struct *work)
{
	assert(!queue && locks == 1 && !work->queued);
	work->queued = true;
}

/* The extracted driver callbacks use only selected ALSA arguments. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "drain-code.h"
#pragma GCC diagnostic pop

#define PERIOD 8192
static struct snd_compr_runtime runtime;
static struct snd_compr_stream stream;
static struct q6apm_graph graph;
static struct q6apm_dai_rtd prtd;
static struct device dev;
static char ring[4 * PERIOD];
static int tests;

static int command(int cmd)
{
	int err;

	assert(!locks);
	if (cmd == SND_COMPR_TRIGGER_PARTIAL_DRAIN)
		stream.partial_drain = true;
	err = q6apm_dai_compr_trigger(NULL, &stream, cmd);
	assert(!locks);
	return err;
}

static void setup(u64 bytes)
{
	assert(!locks && !prtd.drain_work.queued);
	graph = (struct q6apm_graph){};
	runtime = (struct snd_compr_runtime){ &prtd, SNDRV_PCM_STATE_RUNNING };
	stream = (struct snd_compr_stream){ &dev, &runtime, false };
	prtd = (struct q6apm_dai_rtd){
		.cstream = &stream, .graph = &graph, .pcm_count = PERIOD,
		.pcm_size = sizeof(ring), .dma_buffer.area = ring,
		.bytes_received = bytes, .state = Q6APM_STREAM_STOPPED,
	};
	notifications = wakes = 0;
}

static void write_done(u32 len)
{
	event_handler_compr(APM_CLIENT_EVENT_DATA_WRITE_DONE, (len << 8) | 3, NULL, &prtd);
	assert(!locks);
}

static void eos_done(void)
{
	event_handler_compr(APM_CLIENT_EVENT_CMD_EOS_DONE, 0, NULL, &prtd);
	assert(!locks);
}

static void complete_work(void)
{
	assert(prtd.drain_work.queued);
	prtd.drain_work.queued = false;
	q6apm_compr_drain_work(&prtd.drain_work);
	assert(!locks);
}

static void play(u32 size, bool partial, bool early_eos, int done_before, bool pause)
{
	int drain = partial ? SND_COMPR_TRIGGER_PARTIAL_DRAIN : SND_COMPR_TRIGGER_DRAIN;
	int writes = (size + PERIOD - 1) / PERIOD;
	int i;

	setup(size);
	assert(!command(SNDRV_PCM_TRIGGER_START));
	assert(!command(SNDRV_PCM_TRIGGER_START));
	for (i = 0; i < done_before; i++)
		write_done(graph.last);
	int before = graph.writes;

	assert(!command(drain));
	assert(command(SND_COMPR_TRIGGER_DRAIN) == -EBUSY);
	if (!graph.eos)
		eos_done();
	assert(!notifications && !prtd.drain_work.queued);
	if (pause && !graph.eos) {
		assert(!command(SNDRV_PCM_TRIGGER_PAUSE_PUSH));
		write_done(graph.last);
		assert(graph.writes == before);
		assert(!command(SNDRV_PCM_TRIGGER_PAUSE_RELEASE));
	}
	for (i = 0; !graph.eos && i < writes; i++)
		write_done(graph.last);

	assert(graph.bytes == size && graph.writes == writes && graph.eos == 1);
	assert(!!(graph.flags & APM_LAST_BUFFER_FLAG) == (partial && before < writes));

	if (early_eos)
		eos_done();
	if (prtd.copied_total != size) {
		assert(!prtd.drain_work.queued);
		write_done(graph.last);
	}
	if (!early_eos)
		eos_done();
	assert(!notifications && graph.eos == 1 && prtd.copied_total == size);
	eos_done();
	runtime.state = SNDRV_PCM_STATE_DRAINING;
	complete_work();
	assert(notifications == 1 && wakes == writes && !stream.partial_drain);
	assert(runtime.state == (partial ? SNDRV_PCM_STATE_RUNNING : SNDRV_PCM_STATE_SETUP));
	assert(prtd.state == (partial ? Q6APM_STREAM_RUNNING : Q6APM_STREAM_STOPPED));
	assert(prtd.drain == Q6APM_DRAIN_IDLE);
	eos_done();
	write_done(graph.last);
	assert(!prtd.drain_work.queued && notifications == 1 && wakes == writes);
	tests++;
}

static void faults(void)
{
	char data[16] = { 'A' };

	setup(PERIOD);
	graph.write_error = -EIO;
	assert(command(SNDRV_PCM_TRIGGER_START) == -EIO);
	assert(!prtd.bytes_sent);
	graph.write_error = 0;
	assert(!command(SNDRV_PCM_TRIGGER_START));
	graph.eos_error = -ENOMEM;
	assert(command(SND_COMPR_TRIGGER_PARTIAL_DRAIN) == -ENOMEM);
	assert(!stream.partial_drain && !graph.eos && prtd.drain == Q6APM_DRAIN_IDLE);
	graph.eos_error = 0;
	assert(!command(SND_COMPR_TRIGGER_DRAIN));
	write_done(0);
	write_done(1);
	assert(!prtd.copied_total);
	write_done(PERIOD);
	eos_done();
	assert(!command(SNDRV_PCM_TRIGGER_STOP));
	complete_work();
	assert(!notifications && !prtd.drain_work.queued);

	for (int i = 0; i < 2; i++) {
		setup(PERIOD + 1);
		assert(!command(SNDRV_PCM_TRIGGER_START));
		assert(!command(SND_COMPR_TRIGGER_DRAIN));
		runtime.state = SNDRV_PCM_STATE_DRAINING;
		if (i)
			graph.eos_error = -EIO;
		else
			graph.write_error = -EIO;
		write_done(PERIOD);
		assert(prtd.bytes_sent == PERIOD + (u32)i && !graph.eos);
		complete_work();
		assert(runtime.state == SNDRV_PCM_STATE_XRUN && !notifications);
	}
	setup(0);
	assert(!command(SNDRV_PCM_TRIGGER_START));
	graph.write_error = -EIO;
	assert(q6apm_compr_copy(NULL, &stream, data, sizeof(data)) == -EIO);
	assert(!prtd.bytes_received && !prtd.bytes_sent && !graph.writes);
	graph.write_error = 0;
	assert(q6apm_compr_copy(NULL, &stream, data, sizeof(data)) == sizeof(data));
	assert(!memcmp(data, ring, sizeof(data)));
	assert(prtd.bytes_received == sizeof(data) && prtd.bytes_sent == sizeof(data));
}

int main(void)
{
	const u32 sizes[] = { 0, 1, PERIOD - 1, PERIOD, PERIOD + 1, 2 * PERIOD,
			      3 * PERIOD + 127, 4 * PERIOD };

	for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++)
		for (int mode = 0; mode < 8; mode++)
			for (u32 n = 0; n <= (sizes[i] + PERIOD - 1) / PERIOD; n++)
				play(sizes[i], mode & 1, mode & 2, n, mode & 4);
	faults();
	printf("PASS %d Q6APM drains plus stop, retry, write and EOS errors\n", tests);
	return 0;
}
