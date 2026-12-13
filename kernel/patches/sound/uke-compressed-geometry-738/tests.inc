// SPDX-License-Identifier: GPL-2.0-only
int main(void)
{
	struct q6apm_graph g = {};
	typeof(*g.port) port = {.id = 7};
	struct audioreach_module m = {.instance_id = 55};
	struct audioreach_module_config c = {
		.bit_width = 24, .bits_per_sample = 32, .sample_rate = 48000,
		.channel_map = {1,2,3,4,5,6,7,8},
	};
	const struct {
		uint32_t codec, expected_fmt, descriptor, stride;
	} cases[] = {
		{SND_AUDIOCODEC_MP3, MEDIA_FMT_ID_MP3, 0, 32},
		{SND_AUDIOCODEC_AAC, MEDIA_FMT_ID_AAC, 12, 32},
		{SND_AUDIOCODEC_FLAC, MEDIA_FMT_ID_FLAC, 20, 32},
		{SND_AUDIOCODEC_OPUS_RAW, MEDIA_FMT_ID_OPUS, 28, 40},
		{SND_AUDIOCODEC_PCM, MEDIA_FMT_ID_PCM, 16, 0},
	};
	g.port = &port;
	for (unsigned int i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
		c.fmt = cases[i].codec;
		bool pcm = c.fmt == SND_AUDIOCODEC_PCM;
		for (unsigned int n = 1; n <= (pcm ? 8 : 4); n++) {
			struct apm_module_param_data *param = (void *)packet;
			struct media_format *header = (void *)(param + 1);
			unsigned int payload = cases[i].descriptor + (pcm ? n : 0);
			unsigned int stride = pcm ? ALIGN(12 + payload, 8) : cases[i].stride;
			c.num_channels = n;
			c.codec.options.opus_d.num_channels = n;
			c.codec.options.opus_d.chan_map.channel_map[7] = 3;
			assert(!audioreach_shmem_set_media_format(&g, &m, &c));
			assert(!outstanding && grant == sizeof(*param) + stride);
			assert(param->param_id == PARAM_ID_MEDIA_FORMAT && param->param_size == stride);
			assert(param->module_instance_id == 55 && !param->error_code);
			assert(header->payload_size == payload && header->fmt_id == cases[i].expected_fmt);
			assert(sizeof(*header) + payload <= stride);
			if (c.fmt == SND_AUDIOCODEC_OPUS_RAW) {
				struct payload_media_fmt_opus_t *opus = (void *)(header + 1);
				assert(opus->channel_mapping[7] == 3 && !opus->reserved[2]);
			}
			if (pcm) {
				struct payload_media_fmt_pcm *fmt = (void *)(header + 1);
				assert(fmt->bits_per_sample == 32 && fmt->bit_width == 24);
				assert(!memcmp(fmt->channel_mapping, c.channel_map, n));
			}
		}
	}
	assert(sent == 24);
	c.num_channels = 2;
	c.fmt = SND_AUDIOCODEC_OPUS_RAW;
	alloc_failure = 1;
	assert(audioreach_shmem_set_media_format(&g, &m, &c) == -ENOMEM);
	alloc_failure = 0;
	c.fmt = 99;
	assert(audioreach_shmem_set_media_format(&g, &m, &c) == -EINVAL);
	assert(!outstanding && sent == 24);
	send_failure = -EIO;
	c.fmt = SND_AUDIOCODEC_FLAC;
	assert(audioreach_shmem_set_media_format(&g, &m, &c) == -EIO);
	assert(!outstanding && sent == 25);
	puts("AudioReach: 24 descriptor layouts and three error paths passed");
}
