/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>

#define READ_ONCE(value) (value)
#define WRITE_ONCE(value, replacement) ((value) = (replacement))
#define container_of(item, type, member) ((type *)((char *)(item) - offsetof(type, member)))
#define guard(kind) check_lock
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define Q6APM_STREAM_RUNNING 1
#define Q6APM_STREAM_STOPPED 2
#define SNDRV_PCM_STREAM_CAPTURE 1
#define SNDRV_PCM_TRIGGER_START 1
#define SNDRV_PCM_TRIGGER_STOP 2
#define SNDRV_PCM_TRIGGER_RESUME 3
#define SNDRV_PCM_TRIGGER_SUSPEND 4
#define SNDRV_PCM_TRIGGER_PAUSE_PUSH 5
#define SNDRV_PCM_TRIGGER_PAUSE_RELEASE 6
#define APM_CLIENT_EVENT_WATERMARK_EVENT 1
#define APM_CLIENT_EVENT_CMD_EOS_DONE 2
#define APM_CLIENT_EVENT_DATA_WRITE_DONE 3
#define APM_CLIENT_EVENT_DATA_READ_DONE 4

struct work_struct { bool pending; };
struct snd_soc_component { int unused; };
struct snd_pcm_runtime { unsigned int periods; void *private_data; };
struct snd_pcm_substream { struct snd_pcm_runtime *runtime; int stream; };
struct q6apm_graph { bool pushpull; unsigned int reads; unsigned int fail_at; };
struct q6apm_dai_rtd {
    struct snd_pcm_substream *substream;
    struct q6apm_graph *graph;
    struct work_struct capture_start_work;
    struct work_struct pcm_period_work;
    bool defer_capture_reads;
    bool capture_active;
    bool pcm_period_closed;
    int pcm_period_lock;
    unsigned int queue_ptr;
    unsigned int last_pos_index;
    int state;
};

static int system_dfl_wq;
static unsigned int xrun;
static unsigned int period_notifications;

static void check_lock(int *lock) { assert(lock); }
static void queue_work(int pool, struct work_struct *work) { work->pending = true; }
static void cancel_work_sync(struct work_struct *work) { work->pending = false; }
static void snd_pcm_stop_xrun(struct snd_pcm_substream *substream) { ++xrun; }
static void q6apm_pcm_period_elapsed(struct q6apm_dai_rtd *prtd) { ++period_notifications; }
static bool q6apm_is_graph_in_push_pull_mode(struct q6apm_graph *graph) { return graph->pushpull; }

static int q6apm_read(struct q6apm_graph *graph)
{
    ++graph->reads;
    return graph->reads == graph->fail_at ? -EIO : 0;
}

#include "q6apm_pcm_capture_start_work.inc"
#include "event_handler.inc"
#include "q6apm_dai_trigger.inc"
#include "q6apm_pcm_period_quiesce.inc"

static void prepare_reads(struct snd_pcm_substream *substream)
{
    struct snd_pcm_runtime *runtime = substream->runtime;
    struct q6apm_dai_rtd *prtd = runtime->private_data;
#include "q6apm_prepare_reads.inc"
}

static void run_pending_start(struct work_struct *work)
{
    assert(work->pending);
    work->pending = false;
    q6apm_pcm_capture_start_work(work);
}

int main(void)
{
    struct q6apm_graph graph = { 0 };
    struct snd_pcm_runtime runtime = { .periods = 8 };
    struct snd_pcm_substream substream = { &runtime, SNDRV_PCM_STREAM_CAPTURE };
    struct q6apm_dai_rtd prtd = {
        .substream = &substream,
        .graph = &graph,
        .defer_capture_reads = true,
        .state = Q6APM_STREAM_RUNNING,
    };
    runtime.private_data = &prtd;

    prepare_reads(&substream);
    assert(graph.reads == 0 && !prtd.capture_start_work.pending);

    event_handler(APM_CLIENT_EVENT_DATA_READ_DONE, 0, NULL, &prtd);
    assert(graph.reads == 0 && period_notifications == 0);

    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    assert(prtd.capture_active && graph.reads == 0);
    run_pending_start(&prtd.capture_start_work);
    assert(graph.reads == 8);
    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    assert(!prtd.capture_start_work.pending);

    event_handler(APM_CLIENT_EVENT_DATA_READ_DONE, 0, NULL, &prtd);
    assert(graph.reads == 9 && period_notifications == 1);

    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_STOP) == 0);
    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_STOP) == 0);
    run_pending_start(&prtd.capture_start_work);
    assert(graph.reads == 9 && !prtd.capture_active);

    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    graph.fail_at = 10;
    run_pending_start(&prtd.capture_start_work);
    assert(graph.reads == 10 && xrun == 1 && !prtd.capture_active);

    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    q6apm_pcm_period_quiesce(&prtd);
    assert(!prtd.capture_start_work.pending && !prtd.capture_active);
    assert(q6apm_dai_trigger(NULL, &substream, SNDRV_PCM_TRIGGER_START) == 0);
    assert(!prtd.capture_start_work.pending);

    prtd.defer_capture_reads = false;
    prepare_reads(&substream);
    assert(graph.reads == 18);
    graph.pushpull = true;
    prepare_reads(&substream);
    assert(graph.reads == 18);
    return 0;
}
