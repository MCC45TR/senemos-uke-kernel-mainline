#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
root=$(realpath "$1")
layer=$(dirname "$(realpath "$0")")
set -euo pipefail
src="$(realpath "$1")/drivers/iio/common/uke-ssc"
driver="$src/uke-ssc-iio.c"
d=$(mktemp -d)
trap 'rm -f "$d/check.c" "$d/check" "$d/check.o"; rmdir "$d"' EXIT
cd "$d"
{
cat <<'C'
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <sys/types.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef unsigned long long u64;
typedef long long s64;
#include "uke-ssc-protocol.c"
enum iio_chan_type { IIO_ACCEL, IIO_ANGL_VEL, IIO_MAGN, IIO_LIGHT, IIO_PROXIMITY,
 IIO_TEMP, IIO_GRAVITY, IIO_ROT, IIO_COUNT,IIO_STEPS };
C
sed -n '/^#define SSC_SENSOR_COUNT/p;/^#define SSC_FLICKER_CHANNELS/p;/^enum ssc_stream_user {/,/^};/p;/^enum ssc_kind {/,/^};/p;/^static const struct ssc_description ssc_descriptions/,/^};/p' "$driver"
sed -n '/^static bool ssc_uid_equal(/,/^}/p; /^static bool ssc_same_pair(/,/^}/p; /^static u32 ssc_rate(/,/^}/p; /^static bool ssc_attributes_usable(/,/^}/p' "$driver"
sed -n '/^static int ssc_algorithm_event(/,/^}/p' "$driver"
cat <<'C'
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BCM_TCS_CMD_VOTE_MASK 16383
#define div_u64(n,d) ((n) / (d))
struct uke_fp { u32 width, unit, table[6]; };
C
sed -n '/^static int uke_fp_encode(/,/^}/p' "$root/drivers/soc/qcom/uke-dcvs-fp.h"
cat "$layer/fixture.c"
} >check.c
for cc in gcc clang; do
    "$cc" -I"$src" -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done
for cc in gcc clang; do
    "$cc" -I"$src" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c "$layer/als-test.c" -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done

# Compile the exact admission functions against the matching UAPI and ELD header.
{
cat <<'C'
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
typedef uint8_t u8;
#define BIT(n) (1U << (n))
#define MAX_ELD_BYTES 128
#include "uapi/sound/compress_params.h"
#include "drm/drm_eld.h"
C
sed -n '/^static bool uke_compr_valid(/,/^}/p' "$root/sound/soc/qcom/qdsp6/q6apm-dai.c"
sed -n '/^static bool uke_dp_lpcm(/,/^}/p' "$root/sound/soc/codecs/hdmi-codec.c"
cat <<'C'
int main(void)
{
	struct snd_codec c = {
		.id = SND_AUDIOCODEC_AAC, .sample_rate = 48000,
		.ch_in = 2, .ch_out = 2,
		.ch_mode = SND_AUDIOMODE_AAC_LC, .format = SND_AUDIOSTREAMFORMAT_MP4ADTS,
	};
	u8 e[MAX_ELD_BYTES] = { [0] = 2 << 3, [2] = 6, [5] = 2 << 4,
		[20] = 15, 4, 1, 9, 4, 1 };
	assert(uke_compr_valid(&c));
	c.format = SND_AUDIOSTREAMFORMAT_RAW;
	assert(!uke_compr_valid(&c));
	c.format = c.ch_mode = 0;
	assert(uke_compr_valid(&c));
	c.ch_in = 6;
	assert(!uke_compr_valid(&c));
	c.ch_in = 2;
	c.id = SND_AUDIOCODEC_FLAC;
	assert(!uke_compr_valid(&c));
	c.options.flac_d.min_blk_size = 16;
	c.options.flac_d.max_blk_size = 65535;
	assert(uke_compr_valid(&c));
	c.options.flac_d.sample_size = 24;
	assert(uke_compr_valid(&c));
	c.options.flac_d.min_frame_size = 500;
	c.options.flac_d.max_frame_size = 200;
	assert(!uke_compr_valid(&c));
	assert(uke_dp_lpcm(e, 8, 0x13));
	assert(uke_dp_lpcm(e, 6, 0x0b));
	assert(!uke_dp_lpcm(e, 8, 0x0b));
	e[21] = 2;
	assert(!uke_dp_lpcm(e, 6, 0x0b));
	e[21] = 4;
	e[22] = 4;
	assert(!uke_dp_lpcm(e, 8, 0x13));
	e[22] = 1;
	e[20] = 0x15;
	assert(!uke_dp_lpcm(e, 6, 0x0b));
	e[20] = 13;
	assert(uke_dp_lpcm(e, 6, 0x0b));
	assert(!uke_dp_lpcm(e, 8, 0x13));
	e[2] = 4;
	assert(!uke_dp_lpcm(e, 6, 0x0b));
	puts("Uke AAC/FLAC and DisplayPort LPCM admission passed");
}
C
} >check.c
for cc in gcc clang; do
    "$cc" -iquote "$root/include" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done

bash "$layer/rear-test.sh" "$root"
bash "$layer/status-test.sh" "$root"
bash "$layer/adsp-test.sh" "$root"
bash "$layer/decoder-test.sh" "$root"
bash "$layer/bcl-test.sh" "$root"
bash "$layer/ipc-test.sh" "$root"

bash "$layer/uart-test.sh" "$root"
bash "$layer/smmu-test.sh" "$root"
