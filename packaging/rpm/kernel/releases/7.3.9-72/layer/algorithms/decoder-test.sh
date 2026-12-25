#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare byte sequences with the AudioReach media_fmt_api_ext.h layout.
set -euo pipefail
root=$(realpath "$1")
s=$root/sound/soc/qcom/qdsp6
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
cd "$d"
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "uapi/sound/compress_params.h"
typedef uint8_t u8;
#define __packed __attribute__((packed))
static void put_unaligned_le16(uint16_t v, void *p) { memcpy(p, &v, 2); }
static void put_unaligned_le32(uint32_t v, void *p) { memcpy(p, &v, 4); }
C
sed -n '/^#define DATA_FORMAT_RAW_COMPRESSED/p; /^struct media_format {/,/^} __packed;/p' "$s/audioreach.h"
sed -n '/^static bool uke_compr_valid(/,/^}/p' "$s/q6apm-dai.c"
sed -n '/^static unsigned int uke_decoder_size(/,/^}/p; /^static int uke_decoder_format(/,/^}/p' "$s/audioreach.c"
cat <<'C'
static void expect(struct snd_codec c, uint32_t fmt, const u8 *data, size_t n)
{
	u8 buf[64];
	struct media_format *h = (void *)(buf + 1);

	memset(buf, 0xa5, sizeof(buf));
	assert(uke_compr_valid(&c));
	assert(uke_decoder_size(c.id) == n);
	assert(!uke_decoder_format(h, &c));
	assert(h->fmt_id == fmt && h->payload_size == n && h->data_format == 6);
	assert(!memcmp(h + 1, data, n) && buf[0] == 0xa5);
	for (size_t i = 1 + sizeof(*h) + n; i < sizeof(buf); i++)
		assert(buf[i] == 0xa5);
	c.ch_out = 1;
	assert(!uke_compr_valid(&c) && uke_decoder_format(h, &c) == -EINVAL);
	c.ch_out = 2;
	c.sample_rate = 44100;
	assert(!uke_compr_valid(&c));
	c.sample_rate = 48000;
	c.pcm_format = 10;
	assert(!uke_compr_valid(&c));
}

int main(void)
{
	struct snd_codec c = {
		.id = SND_AUDIOCODEC_ALAC, .ch_in = 2, .ch_out = 2,
		.sample_rate = 48000, .bit_rate = 0x10203,
		.options.alac_d = {4096, 0, 40, 10, 14, 255, 0x4000}
	};
	u8 alac[] = {0,16,0,0,0,16,40,10,14,2,255,0,0,64,0,0,3,2,1,0,128,187,0,0,0,0,0,0};
	u8 ape[] = {0,0,208,7,0,0,0,0,0,32,1,0,0,4,0,0,12,0,0,0,16,0,2,0,128,187,0,0,1,0,0,0};
	u8 vorbis[] = {1,0,0,0};

	expect(c, 0x09001002, alac, sizeof(alac));
	c.options.alac_d.max_run = 0x100ff;
	assert(!uke_compr_valid(&c));
	c.id = SND_AUDIOCODEC_APE;
	c.options.ape_d = (struct snd_dec_ape){0,2000,0,73728,1024,12,1};
	expect(c, 0x09001003, ape, sizeof(ape));
	c.options.ape_d.final_frame_blocks = 73729;
	assert(!uke_compr_valid(&c));
	c.options.ape_d.final_frame_blocks = 738;
	c.options.ape_d.compression_level = 999;
	assert(!uke_compr_valid(&c));
	c.id = SND_AUDIOCODEC_VORBIS;
	c.profile = SND_AUDIOPROFILE_VORBIS;
	c.ch_mode = SND_AUDIOMODE_VORBIS;
	assert(!uke_compr_valid(&c));
	c.format = 1;
	expect(c, 0x09001005, vorbis, sizeof(vorbis));
	assert(!uke_decoder_size(SND_AUDIOCODEC_OPUS_RAW));
	puts("Uke ALAC, APE and length-prefixed Vorbis payloads passed");
}
C
} >check.c
for cc in gcc clang; do
    "$cc" -iquote "$root/include" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done
