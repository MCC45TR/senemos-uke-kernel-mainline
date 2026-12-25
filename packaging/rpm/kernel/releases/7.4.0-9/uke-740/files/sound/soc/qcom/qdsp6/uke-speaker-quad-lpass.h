/* SPDX-License-Identifier: GPL-2.0-only */
/* Included after the original LPASS callbacks, before q6tdm_ops. */
#include "uke-speaker-quad.h"
#include "uke-speaker-quad-transport.h"
#include "uke-fs19xx-runtime.h"
#include <sound/uke-fs19xx-guard.h>
#include "uke-speaker-surround-stream.h"

static bool uke_quad_target(const struct snd_soc_dai *dai)
{
	return dai->id == SECONDARY_TDM_RX_0 &&
		of_machine_is_compatible("xiaomi,uke") &&
		of_machine_is_compatible("qcom,sm7675");
}

struct uke_quad_context {
	struct q6apm_lpass_dai_data *data;
	struct snd_soc_dai *dai;
};

static int uke_quad_mfc_apply(void *context, const unsigned int *map)
{
	struct uke_quad_context *ctx = context;
	struct q6apm_graph *graph = ctx->data->graph[ctx->dai->id];
	struct audioreach_module_config cfg;
	struct audioreach_sub_graph *sg;
	struct audioreach_container *container;
	struct audioreach_module *module, *mfc = NULL;
	int ret;

	if (uke_quad_turn(map, 4) < 0)
		return -EINVAL;
	/* Idle requests are retained for prepare without starting a DSP graph. */
	if (!graph || !ctx->data->uke_quad_inputs || ctx->data->priv[ctx->dai->id].stop_error)
		return 0;
	if (!q6apm_fs19xx_graph(graph))
		return -EOPNOTSUPP;
	cfg = ctx->data->module_config[ctx->dai->id];
	if (cfg.num_channels != 4 || cfg.sample_rate != 48000 ||
	    cfg.bit_width != 16 || cfg.direction != SNDRV_PCM_STREAM_PLAYBACK)
		return -EINVAL;
	list_for_each_entry(sg, &graph->info->sg_list, node) {
		list_for_each_entry(container, &sg->container_list, node) {
			list_for_each_entry(module, &container->modules_list, node) {
				if (module->module_id != MODULE_ID_MFC)
					continue;
				/* The admitted Uke protection graph has exactly one MFC
				 * before RX 0x4040. Never alter RX, TX, VI or TDM. */
				if (mfc || module->instance_id != 0x442e)
					return -EINVAL;
				mfc = module;
			}
		}
	}
	if (!mfc)
		return -ENODEV;
	/* A graph can survive hw_params while the compositor returns to zero.
	 * Remember custom coefficients even while no input layout is active.
	 * A failed command may have reached the mixer, so err on the safe side.
	 */
	ctx->data->uke_quad_custom = true;
	if (ctx->data->uke_quad_inputs == 2)
		return audioreach_uke_stereo_matrix(graph, mfc, map);
	if (ctx->data->uke_quad_inputs == 6 || ctx->data->uke_quad_inputs == 8)
		return audioreach_uke_surround_matrix(graph, mfc, map);
	ret = audioreach_uke_quad_matrix(graph, mfc, map);
	if (!ret && !uke_quad_turn(map, 4))
		ctx->data->uke_quad_custom = false;
	return ret;
}

static void uke_quad_mfc_fault(void *context)
{
	(void)context;
	q6apm_fs19xx_fault();
}

static const struct uke_quad_route_ops uke_quad_ops = {
	.apply = uke_quad_mfc_apply,
	.fault = uke_quad_mfc_fault,
};

/* DAI channel maps are zero-based program-channel indices in physical output
 * order. Only the four display rotations are admitted, not arbitrary mixing. */
static int uke_quad_set_map(struct snd_soc_dai *dai, unsigned int tx_num,
			    const unsigned int *tx, unsigned int rx_num,
			    const unsigned int *rx)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);
	struct uke_quad_context context = { data, dai };
	int turn;

	if (!uke_quad_target(dai) || tx_num || tx)
		return -EINVAL;
	turn = uke_quad_turn(rx, rx_num);
	if (turn < 0)
		return turn;
	guard(mutex)(&data->uke_quad_lock);
	return uke_quad_route(&context, &uke_quad_ops, &data->uke_quad_turn, turn);
}

static int uke_quad_get_map(const struct snd_soc_dai *dai, unsigned int *tx_num,
			    unsigned int *tx, unsigned int *rx_num,
			    unsigned int *rx)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);

	if (!uke_quad_target(dai) || !tx_num || !rx_num || !rx)
		return -EINVAL;
	(void)tx;
	guard(mutex)(&data->uke_quad_lock);
	if (data->uke_quad_turn > 3)
		return -EUCLEAN;
	*tx_num = 0;
	*rx_num = 4;
	memcpy(rx, uke_quad_sources[data->uke_quad_turn], sizeof(uke_quad_sources[0]));
	return 0;
}

static int uke_quad_prepare(struct snd_pcm_substream *substream, struct snd_soc_dai *dai)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);
	struct uke_quad_context context = { data, dai };
	int channels, ret;

	if (!uke_quad_target(dai))
		return q6apm_lpass_dai_prepare(substream, dai);
	guard(mutex)(&data->uke_quad_lock);
	/* A failed re-prepare must never reuse the previous channel layout. */
	data->uke_quad_inputs = 0;
	if (!data->graph[dai->id])
		data->uke_quad_custom = false;
	if (data->uke_quad_turn >= ARRAY_SIZE(uke_quad_sources))
		return -EUCLEAN;
	channels = uke_surround_stream_channels(substream);
	if (channels < 0)
		return channels;
	ret = q6apm_lpass_dai_prepare(substream, dai);
	if (ret < 0)
		return ret;
	data->uke_quad_inputs = channels;
	/* Preserve the default prepare command stream exactly. In particular,
	 * never repeat OUTPUT_MEDIA_FORMAT after graph_prepare, even at zero.
	 * Non-default rotation uses the dedicated unity-matrix coefficient API. */
	if (!data->uke_quad_turn && data->uke_quad_inputs == 4 && !data->uke_quad_custom)
		return 0;
	ret = uke_quad_mfc_apply(&context, uke_quad_sources[data->uke_quad_turn]);
	if (ret < 0) {
		data->uke_quad_inputs = 0;
		q6apm_fs19xx_fault();
		q6i2s_lpass_dai_shutdown(substream, dai);
	}
	return ret;
}

static int uke_quad_startup(struct snd_pcm_substream *substream, struct snd_soc_dai *dai)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);

	if (!uke_quad_target(dai))
		return q6apm_lpass_dai_startup(substream, dai);
	guard(mutex)(&data->uke_quad_lock);
	return q6apm_lpass_dai_startup(substream, dai);
}

static void uke_quad_shutdown(struct snd_pcm_substream *substream, struct snd_soc_dai *dai)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);

	if (!uke_quad_target(dai)) {
		q6i2s_lpass_dai_shutdown(substream, dai);
		return;
	}
	guard(mutex)(&data->uke_quad_lock);
	q6i2s_lpass_dai_shutdown(substream, dai);
	data->uke_quad_inputs = 0;
}

static int uke_quad_hw_params(struct snd_pcm_substream *substream,
			      struct snd_pcm_hw_params *params, struct snd_soc_dai *dai)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);

	if (!uke_quad_target(dai))
		return q6dma_hw_params(substream, params, dai);
	guard(mutex)(&data->uke_quad_lock);
	data->uke_quad_inputs = 0;
	return q6dma_hw_params(substream, params, dai);
}

static int uke_quad_trigger(struct snd_pcm_substream *substream, int cmd,
			    struct snd_soc_dai *dai)
{
	struct q6apm_lpass_dai_data *data = dev_get_drvdata(dai->dev);

	if (!uke_quad_target(dai))
		return q6apm_lpass_dai_trigger(substream, cmd, dai);
	guard(mutex)(&data->uke_quad_lock);
	/* Only a completed prepare may start this graph. Leave stop and
	 * suspend available while an old stream is being torn down.
	 */
	if ((cmd == SNDRV_PCM_TRIGGER_START || cmd == SNDRV_PCM_TRIGGER_RESUME ||
	     cmd == SNDRV_PCM_TRIGGER_PAUSE_RELEASE) &&
	    (!data->graph[dai->id] || !data->uke_quad_inputs))
		return -EPIPE;
	return q6apm_lpass_dai_trigger(substream, cmd, dai);
}
