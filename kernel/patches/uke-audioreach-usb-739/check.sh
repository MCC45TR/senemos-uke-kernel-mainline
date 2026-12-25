#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
d=$(realpath "$1")/sound/soc/qcom/qdsp6
w=$(mktemp -d)
trap 'rm -f "$w"/{test.c,test,test.o}; rmdir "$w"' EXIT
cd "$w"
{
cat <<'C'
#include <assert.h>
#undef static_assert
#define static_assert(e) _Static_assert(e, #e)
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <sound/compress_params.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define __packed __attribute__((packed))
#define SNDRV_PCM_STREAM_PLAYBACK 0
#define SNDRV_CARDS 32
C
sed -n -E '/^#define (DATA_FORMAT_FIXED_POINT|AR_PCM_MAX_NUM_CHANNEL|PARAM_ID_USB_AUDIO_INTF_CFG|PARAM_ID_HW_EP_FRAME_SIZE_FACTOR|PARAM_ID_HW_EP_MF_CFG)[[:space:]]/p
/^struct apm_module_param_data +\{/,/^\}/p
/^struct param_id_hw_ep_mf \{/,/^\}/p
/^struct audioreach_module_config \{/,/^\}/p' "$d/audioreach.h"
sed -n -E '/^struct apm_module_hw_ep_mf_cfg \{/,/^\}/p
/^struct apm_module_frame_size_factor_cfg \{/,/^\}/p
/^struct apm_usb_playback_cfg \{/,/^\}/p
/^static int audioreach_usb_pack\(/,/^\}/p' "$d/audioreach.c"
sed -n '/^static int q6usb_playback_token(/,/^}/p' "$d/q6usb.c"
cat <<'C'
#define Q6_USB_SID_MASK 0xf
struct q6usb_offload {
	u16 intr_num;
	u8 sid;
};
C
sed -n '/^static int q6usb_uke_params(/,/^}/p' "$d/q6usb.c"
cat <<'C'
static void check_uke_params(void)
{
	struct q6usb_offload cfg = {0};
	u32 v[] = { 2, 11, 0x100b, 0 };

	assert(q6usb_uke_params(2, 11, 0x100b, 0, &cfg) == 0);
	assert(cfg.intr_num == 2 && cfg.sid == 11);
	for (int n = 0; n < 4; ++n) {
		for (int b = 0; b < 32; ++b) {
			cfg.intr_num = 0;
			cfg.sid = 0;
			v[n] ^= 1U << b;
			assert(q6usb_uke_params(v[0], v[1], v[2], v[3], &cfg) == -EINVAL);
			assert(!cfg.intr_num && !cfg.sid);
			v[n] ^= 1U << b;
		}
	}
	puts("Uke USB QMI 32-bit cells and 128 altered values passed");
}
C
cat <<'C'
int main(void)
{
	check_uke_params();
	struct apm_usb_playback_cfg p;
	struct audioreach_module_config c = {
		.usb_rx = true, .sample_rate = 48000, .num_channels = 2,
		.data_format = 1, .bit_width = 16, .bits_per_sample = 16,
	};
	u32 token;
	u32 words[20] = {
		1234, 0x08001017, 12, 0, 48000, (2 << 16) | 16, 1, 0,
		1234, 0x08001018, 4, 0, 1, 0,
		1234, 0x080010d6, 8, 0, 0, 0
	};

	for (int card = 0; card < SNDRV_CARDS; card++) {
		for (unsigned int pcm = 0; pcm <= 255; pcm++) {
			assert(!q6usb_playback_token(card, pcm, &token));
			assert(token == (((u32)card << 16) | (pcm << 8)));
			words[18] = token;
			c.usb_token = token;
			memset(&p, 0x5a, sizeof(p));
			assert(!audioreach_usb_pack(&p, 1234, &c));
			assert(!memcmp(words, &p, sizeof(words)));
		}
	}
	assert(q6usb_playback_token(1, 256, &token) == -ERANGE);
	assert(q6usb_playback_token(-1, 0, &token) == -ERANGE);
	assert(q6usb_playback_token(32, 0, &token) == -ERANGE);
	assert(audioreach_usb_pack(&p, 0, &c) == -EINVAL);
#define INVALID(field, v) do { struct audioreach_module_config bad = c; bad.field = v; \
	assert(audioreach_usb_pack(&p, 1234, &bad) == -EINVAL); } while (0)
	INVALID(direction, 1);
	INVALID(usb_rx, false);
	INVALID(usb_token, 1);
	INVALID(sample_rate, 44100);
	INVALID(num_channels, 4);
	INVALID(bit_width, 24);
	INVALID(bits_per_sample, 32);
	INVALID(data_format, 5);
	puts("USB playback parameter layout, 8192 device pairs and 12 refusals passed");
}
C
} >test.c
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c test.c
    gcc -fsanitize=undefined test.o -o test
    ./test
done
