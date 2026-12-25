/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_SPEAKER_SURROUND_STREAM_H
#define UKE_SPEAKER_SURROUND_STREAM_H

#include <sound/compress_driver.h>

static inline bool uke_surround_channels_valid(unsigned int channels)
{
	return channels == 4 || channels == 6 || channels == 8;
}

/* Called from the BE prepare callback under the ASoC PCM and quad locks.
 * Read actual PCM FE parameters. Compressed playback has no PCM parameters
 * and its admitted topology decodes two channels into this four-slot backend.
 * Multiple FE users may share this graph only with the same channel layout. */
static int uke_surround_stream_channels(struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *be;
	struct snd_soc_dpcm *dpcm;
	unsigned int channels = 0;

	if (!substream || substream->stream != SNDRV_PCM_STREAM_PLAYBACK)
		return -EINVAL;
	be = snd_soc_substream_to_rtd(substream);
	if (!be || !be->dai_link || !be->dai_link->no_pcm)
		return -EINVAL;
	for_each_dpcm_fe(be, SNDRV_PCM_STREAM_PLAYBACK, dpcm) {
		struct snd_soc_pcm_runtime *fe = dpcm->fe;
		struct snd_pcm_hw_params *params;
		unsigned int count;
		snd_pcm_format_t format;

		if (!fe || !fe->dai_link || !fe->dai_link->dynamic ||
		    fe->dai_link->num_cpus != 1)
			return -EINVAL;

		switch (snd_soc_rtd_to_cpu(fe, 0)->id) {
		case 3: /* MultiMedia4 Compressed Playback */
			if (!fe->compr || fe->compr->direction != SND_COMPRESS_PLAYBACK)
				return -EINVAL;
			count = 2;
			break;
		case 1: /* MultiMedia2 PCM */
			if (fe->compr)
				return -EINVAL;
			params = &fe->dpcm[SNDRV_PCM_STREAM_PLAYBACK].hw_params;
			count = params_channels(params);
			format = params_format(params);
			if (!uke_surround_channels_valid(count) ||
			    params_rate(params) != 48000 ||
			    (format != SNDRV_PCM_FORMAT_S16_LE &&
			     format != SNDRV_PCM_FORMAT_S24_LE &&
			     format != SNDRV_PCM_FORMAT_S32_LE))
				return -EINVAL;
			break;
		default:
			return -EINVAL;
		}
		if (channels && channels != count)
			return -EBUSY;
		channels = count;
	}
	if (!channels)
		return -ENOLINK;
	return channels;
}
#endif
