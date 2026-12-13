// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "dt-bindings/sound/qcom,q6dsp-lpass-ports.h"

enum {
    SNDRV_PCM_STREAM_CAPTURE = 1,
    SNDRV_PCM_TRIGGER_STOP = 0,
    SNDRV_PCM_TRIGGER_START = 1,
    SNDRV_PCM_TRIGGER_PAUSE_PUSH = 3,
    SNDRV_PCM_TRIGGER_PAUSE_RELEASE = 4,
    SNDRV_PCM_TRIGGER_SUSPEND = 5,
    SNDRV_PCM_TRIGGER_RESUME = 6,
};
struct q6apm_graph { bool protected; };
struct q6apm_lpass_dai_data {
    bool is_port_started[128];
    struct q6apm_graph *graph[128];
};
struct snd_pcm_substream { int stream; };
struct snd_soc_dai { void *dev; int id; };

static bool uke;
static unsigned graph_stops, graph_starts;
static int dsp_error;
static void *dev_get_drvdata(void *dev) { return dev; }
static bool of_machine_is_compatible(const char *compatible)
{
    assert(!strcmp(compatible, "xiaomi,uke"));
    return uke;
}
static bool q6apm_fs19xx_graph(struct q6apm_graph *graph) { return graph->protected; }
static int q6apm_graph_start(struct q6apm_graph *graph)
{
    assert(graph);
    graph_starts++;
    return dsp_error;
}
static int q6apm_graph_stop(struct q6apm_graph *graph)
{
    assert(graph);
    graph_stops++;
    return dsp_error;
}

enum { RPROC_OFFLINE, RPROC_RUNNING, RPROC_CRASHED };
enum { QCOM_PAS_STOP_IDLE, KOBJ_CHANGE };
struct work_struct { int value; };
struct device { int kobj; void *parent; };
struct rproc {
    struct work_struct crash_handler;
    struct device dev;
    int lock, state, crash_cnt;
    const char *name;
    bool deleting, auto_recovery_once, recovery_disabled;
    void *priv;
};
struct qcom_pas {
    int proxy_regulator_level, proxy_regulator_count, pas_id, stop_phase;
    bool cdsp_start_failed;
    void *sysmon;
};
static struct rproc *observed;
static int events, recovery_calls, relax_calls, halts, preparations;
static int recovery_result, halt_result;
static bool publish_recovered, attempted_before_event;
static int recovered_state;
#define READ_ONCE(value) (value)
#define container_of(pointer, type, member) ((type *)((char *)(pointer) - offsetof(type, member)))
#define dev_dbg(dev, ...) (void)(dev)
#define dev_err(dev, ...) (void)(dev)
#define dev_warn(dev, ...) (void)(dev)

static void mutex_lock(int *lock) { assert(!(*lock)++); }
static void mutex_unlock(int *lock) { assert((*lock)-- == 1); }
static void pm_relax(void *parent) { assert(parent == observed); relax_calls++; }
static void sysfs_notify(int *kobj, void *group, const char *attribute)
{
    assert(kobj == &observed->dev.kobj && !group && !strcmp(attribute, "state"));
}
static int kobject_uevent_env(int *kobj, int action, char **env)
{
    assert(kobj == &observed->dev.kobj && action == KOBJ_CHANGE && !env[1]);
    publish_recovered = !strcmp(env[0], "RPROC_EVENT=recovered");
    assert(publish_recovered || !strcmp(env[0], "RPROC_EVENT=crash"));
    attempted_before_event = recovery_calls > 0;
    events++;
    return 0;
}
static int rproc_trigger_recovery(struct rproc *rproc)
{
    assert(rproc == observed && !rproc->lock && rproc->state == RPROC_CRASHED);
    recovery_calls++;
    rproc->state = recovered_state;
    return recovery_result;
}
static int qcom_pas_halt(struct qcom_pas *pas)
{
    assert(pas);
    halts++;
    return halt_result;
}
static void qcom_sysmon_prepare_shutdown(void *sysmon, bool crashed)
{
    (void)sysmon;
    (void)crashed;
    preparations++;
}

#include "mic-trigger.h"
#include "crash-worker.h"
#include "pas-prepare.h"

static void microphone_trigger_cases(void)
{
    struct q6apm_lpass_dai_data data = {};
    struct snd_pcm_substream capture = { .stream = SNDRV_PCM_STREAM_CAPTURE };
    struct snd_pcm_substream playback = {};
    struct snd_soc_dai dai = { .dev = &data, .id = TX_CODEC_DMA_TX_3 };
    struct q6apm_graph graph = {};
    int id = dai.id;

    data.graph[id] = &graph;
    data.is_port_started[id] = true;
    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_STOP, &dai));
    assert(!graph_stops && data.is_port_started[id]);
    uke = true;

    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_PAUSE_PUSH, &dai));
    assert(!q6apm_lpass_dai_trigger(&playback, SNDRV_PCM_TRIGGER_STOP, &dai));
    assert(!graph_stops && data.is_port_started[id]);
    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_STOP, &dai));
    assert(graph_stops == 1 && !data.is_port_started[id]);
    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_STOP, &dai));
    assert(graph_stops == 1);
    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_START, &dai));
    assert(graph_starts == 1 && data.is_port_started[id]);

    dsp_error = -ETIMEDOUT;
    assert(q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_SUSPEND, &dai) == -ETIMEDOUT);
    assert(graph_stops == 2 && !data.is_port_started[id]);
    dsp_error = 0;

    dai.id = 40;
    data.graph[40] = &graph;
    data.is_port_started[40] = true;
    assert(!q6apm_lpass_dai_trigger(&capture, SNDRV_PCM_TRIGGER_STOP, &dai));
    assert(graph_stops == 2 && data.is_port_started[40]);

    graph.protected = true;
    assert(!q6apm_lpass_dai_trigger(&playback, SNDRV_PCM_TRIGGER_PAUSE_PUSH, &dai));
    assert(graph_stops == 3 && !data.is_port_started[40]);
}

static void crash_worker_case(bool once, bool disabled, int count, int result,
                              int post_state, int expected_calls, bool expected_recovered)
{
    struct rproc rproc = {
        .state = RPROC_RUNNING,
        .crash_cnt = count,
        .name = "adsp",
        .auto_recovery_once = once,
        .recovery_disabled = disabled,
    };
    rproc.dev.parent = observed = &rproc;
    events = recovery_calls = relax_calls = 0;
    recovered_state = post_state;
    recovery_result = result;
    rproc_crash_handler_work(&rproc.crash_handler);
    assert(events == 1 && relax_calls == 1 && rproc.crash_cnt == count + 1 && !rproc.lock);
    assert(recovery_calls == expected_calls);
    assert(attempted_before_event == (once && expected_calls));
    assert(publish_recovered == expected_recovered);
    if (rproc.state == RPROC_CRASHED) {
        rproc_crash_handler_work(&rproc.crash_handler);
        assert(events == 1 && relax_calls == 2 && rproc.crash_cnt == count + 1);
        assert(recovery_calls == expected_calls && !rproc.lock);
    }
}

static void pas_order_cases(void)
{
    struct qcom_pas pas = {};
    struct rproc rproc = { .priv = &pas, .state = RPROC_RUNNING, .auto_recovery_once = true };

    assert(!qcom_pas_prepare_stop(&rproc) && !halts && !preparations);
    rproc.state = RPROC_CRASHED;
    halt_result = -EIO;
    assert(qcom_pas_prepare_stop(&rproc) == -EIO && halts == 1 && !preparations);
    halt_result = 0;
    assert(!qcom_pas_prepare_stop(&rproc) && halts == 2 && !preparations);
    rproc.auto_recovery_once = false;
    assert(!qcom_pas_prepare_stop(&rproc) && halts == 2);
    pas.proxy_regulator_level = 1;
    pas.proxy_regulator_count = 3;
    pas.pas_id = 18;
    assert(!qcom_pas_prepare_stop(&rproc) && halts == 3 && preparations == 1);
}

int main(void)
{
    microphone_trigger_cases();
    crash_worker_case(true, false, 0, 0, RPROC_RUNNING, 1, true);
    crash_worker_case(true, false, 0, -EIO, RPROC_CRASHED, 1, false);
    crash_worker_case(true, false, 0, -ENOENT, RPROC_OFFLINE, 1, false);
    crash_worker_case(true, false, 0, 0, RPROC_CRASHED, 1, false);
    crash_worker_case(true, false, 1, 0, RPROC_RUNNING, 0, false);
    crash_worker_case(true, true, 0, 0, RPROC_RUNNING, 0, false);
    crash_worker_case(false, false, 2, 0, RPROC_RUNNING, 1, false);
    crash_worker_case(false, true, 0, 0, RPROC_RUNNING, 0, false);
    pas_order_cases();
    puts("Uke microphone STOP, one-shot core recovery and secure PAS halt cases passed.");
}
