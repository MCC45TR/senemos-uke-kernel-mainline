// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>

typedef long snd_pcm_sframes_t;
typedef unsigned long snd_pcm_uframes_t;

enum {
	SNDRV_PCM_STATE_OPEN,
	SNDRV_PCM_STATE_SETUP,
	SNDRV_PCM_STATE_PREPARED,
	SNDRV_PCM_STATE_RUNNING,
	SNDRV_PCM_STATE_PAUSED,
	SNDRV_PCM_STATE_DRAINING,
	SNDRV_PCM_STATE_XRUN,
	SNDRV_PCM_STATE_SUSPENDED,
};

enum { Q6APM_STREAM_IDLE, Q6APM_STREAM_STOPPED, Q6APM_STREAM_RUNNING };
enum { SNDRV_PCM_STREAM_PLAYBACK, SNDRV_PCM_STREAM_CAPTURE };

struct snd_soc_component { void *dev; };
struct q6apm_graph {
	bool push_pull;
	unsigned int attempts;
	unsigned int fail_on;
};
struct q6apm_dai_rtd {
	struct q6apm_graph *graph;
	snd_pcm_uframes_t queue_ptr;
	unsigned int pcm_count;
	int state;
};
struct snd_pcm_mmap_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime {
	void *private_data;
	struct snd_pcm_mmap_control *control;
	snd_pcm_uframes_t boundary;
	snd_pcm_uframes_t period_size;
	unsigned int periods;
	int state;
	snd_pcm_sframes_t queued_frames;
};
struct snd_pcm_substream {
	struct snd_pcm_runtime *runtime;
	int stream;
};

#define READ_ONCE(value) (value)
#define min_t(type, x, y) ((type)(x) < (type)(y) ? (type)(x) : (type)(y))
#define NO_TIMESTAMP 0
#define dev_err(dev, ...) ((void)(dev))

static bool q6apm_is_graph_in_push_pull_mode(struct q6apm_graph *graph)
{
	return graph->push_pull;
}

static int q6apm_write_async(struct q6apm_graph *graph, unsigned int bytes,
			     unsigned int msw, unsigned int lsw, unsigned int flags)
{
	assert(bytes == 1920 && msw == 0 && lsw == 0 && flags == NO_TIMESTAMP);
	return ++graph->attempts == graph->fail_on ? -EBUSY : 0;
}

static snd_pcm_sframes_t snd_pcm_playback_hw_avail(struct snd_pcm_runtime *runtime)
{
	return runtime->queued_frames;
}

#include "q6apm-playback-ack.inc"

static void check_queue(int direction, bool push_pull, int graph_state,
			int pcm_state, snd_pcm_uframes_t app, snd_pcm_uframes_t cursor,
			snd_pcm_sframes_t queued, unsigned int fail_on, int expected_ret,
			unsigned int expected_attempts, snd_pcm_uframes_t expected_cursor)
{
	struct q6apm_graph graph = { .push_pull = push_pull, .fail_on = fail_on };
	struct q6apm_dai_rtd private_data = {
		.graph = &graph, .queue_ptr = cursor, .pcm_count = 1920, .state = graph_state,
	};
	struct snd_pcm_mmap_control control = { .appl_ptr = app };
	struct snd_pcm_runtime runtime = {
		.private_data = &private_data, .control = &control, .boundary = 15360,
		.period_size = 480, .periods = 4, .state = pcm_state, .queued_frames = queued,
	};
	struct snd_pcm_substream substream = { .runtime = &runtime, .stream = direction };
	struct snd_soc_component component = {};

	assert(q6apm_dai_ack(&component, &substream) == expected_ret);
	assert(graph.attempts == expected_attempts);
	assert(private_data.queue_ptr == expected_cursor);
}

int main(void)
{
	const int active[] = { SNDRV_PCM_STATE_PREPARED, SNDRV_PCM_STATE_RUNNING,
		SNDRV_PCM_STATE_PAUSED, SNDRV_PCM_STATE_DRAINING };
	const int inactive[] = { SNDRV_PCM_STATE_OPEN, SNDRV_PCM_STATE_SETUP,
		SNDRV_PCM_STATE_XRUN, SNDRV_PCM_STATE_SUSPENDED };

	for (unsigned int index = 0; index < sizeof(active) / sizeof(active[0]); index++)
		check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, active[index],
			    960, 0, 960, 0, 0, 2, 960);
	for (unsigned int index = 0; index < sizeof(inactive) / sizeof(inactive[0]); index++)
		check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, inactive[index],
			    480, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_STOPPED, SNDRV_PCM_STATE_RUNNING,
		    480, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_IDLE, SNDRV_PCM_STATE_PREPARED,
		    480, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_CAPTURE, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    480, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, true, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    480, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    480, 14880, 960, 0, 0, 2, 480);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    480, 960, 480, 0, 0, 0, 960);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    960, 0, 480, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    2399, 0, 2399, 0, 0, 4, 1920);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    479, 0, 479, 0, 0, 0, 0);
	check_queue(SNDRV_PCM_STREAM_PLAYBACK, false, Q6APM_STREAM_RUNNING, SNDRV_PCM_STATE_RUNNING,
		    1920, 0, 1920, 2, -EBUSY, 2, 480);
	puts("PCM playback queue: 18 state, wrap, bounds and send-error cases passed");
}
