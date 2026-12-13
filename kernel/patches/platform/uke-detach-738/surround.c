// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>

enum { SNDRV_PCM_TRIGGER_START, SNDRV_PCM_TRIGGER_RESUME,
       SNDRV_PCM_TRIGGER_PAUSE_RELEASE, SNDRV_PCM_TRIGGER_STOP,
       SNDRV_PCM_TRIGGER_SUSPEND, SNDRV_PCM_TRIGGER_PAUSE_PUSH };
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define guard(type) (void)
#define dev_get_drvdata(dev) (dev)
struct snd_pcm_substream;
struct snd_pcm_hw_params;
struct q6apm_lpass_dai_data {
	int uke_quad_lock;
	unsigned int uke_quad_inputs, uke_quad_turn;
	void *graph[2];
};
struct snd_soc_dai { struct q6apm_lpass_dai_data *dev; int id; };
struct uke_quad_context { struct q6apm_lpass_dai_data *data; struct snd_soc_dai *dai; };
static const unsigned int uke_quad_sources[4][4];
static int channels, graph_error, matrix_error, faults, triggers, matrices;
static bool uke_quad_target(struct snd_soc_dai *dai) { return !dai->id; }
static int uke_surround_stream_channels(struct snd_pcm_substream *sub) { return channels; }
static int q6apm_lpass_dai_prepare(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	dai->dev->graph[dai->id] = graph_error ? NULL : dai;
	return graph_error;
}
static int uke_quad_mfc_apply(struct uke_quad_context *ctx, const unsigned int *map)
{
	assert(ctx->data->graph[0] && ctx->data->uke_quad_inputs == (unsigned int)channels);
	++matrices;
	return matrix_error;
}
static void q6apm_fs19xx_fault(void) { ++faults; }
static void q6i2s_lpass_dai_shutdown(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	dai->dev->graph[dai->id] = NULL;
}
static int q6apm_lpass_dai_trigger(struct snd_pcm_substream *sub, int cmd,
				  struct snd_soc_dai *dai)
{
	++triggers;
	return 0;
}
static int q6dma_hw_params(struct snd_pcm_substream *sub, struct snd_pcm_hw_params *params,
			   struct snd_soc_dai *dai) { return 0; }
#include "surround.inc"

static void check_triggers(struct snd_soc_dai *dai, bool ready)
{
	for (int cmd = 0; cmd <= SNDRV_PCM_TRIGGER_PAUSE_PUSH; ++cmd) {
		bool pass = ready || cmd >= SNDRV_PCM_TRIGGER_STOP;
		int before = triggers;
		assert(uke_quad_trigger(NULL, cmd, dai) == (pass ? 0 : -EPIPE));
		assert(triggers == before + pass);
	}
}

int main(void)
{
	struct q6apm_lpass_dai_data data = {0};
	struct snd_soc_dai dai = { &data, 0 };
	check_triggers(&dai, false);
	for (int n = 2; n <= 8; n += 2) {
		for (unsigned int turn = 0; turn < 4; ++turn) {
			int before = matrices;
			data.uke_quad_turn = turn;
			channels = n;
			assert(!uke_quad_hw_params(NULL, NULL, &dai));
			assert(!uke_quad_prepare(NULL, &dai));
			assert(matrices == before + (n != 4 || turn));
			check_triggers(&dai, true);
			channels = -EBUSY;
			assert(uke_quad_prepare(NULL, &dai) == -EBUSY);
			assert(data.graph[0] && !data.uke_quad_inputs);
			check_triggers(&dai, false);
			channels = n;
			graph_error = -EIO;
			assert(uke_quad_prepare(NULL, &dai) == -EIO);
			assert(!data.uke_quad_inputs);
			check_triggers(&dai, false);
			graph_error = 0;
			if (n != 4 || turn) {
				int prior = faults;
				matrix_error = -ETIMEDOUT;
				assert(uke_quad_prepare(NULL, &dai) == -ETIMEDOUT);
				assert(!data.graph[0] && !data.uke_quad_inputs && faults == prior + 1);
				matrix_error = 0;
				check_triggers(&dai, false);
			}
			assert(!uke_quad_prepare(NULL, &dai));
			check_triggers(&dai, true);
			assert(!uke_quad_hw_params(NULL, NULL, &dai));
			check_triggers(&dai, false);
			uke_quad_shutdown(NULL, &dai);
			check_triggers(&dai, false);
		}
	}
	data.uke_quad_inputs = 8;
	check_triggers(&dai, false);
	data.uke_quad_turn = 4;
	assert(uke_quad_prepare(NULL, &dai) == -EUCLEAN);
	dai.id = 1;
	check_triggers(&dai, true);
	puts("Speaker prepare, retry, teardown, 2/4/6/8-channel transitions and rotation passed");
}
