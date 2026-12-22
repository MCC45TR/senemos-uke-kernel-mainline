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
