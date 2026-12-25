#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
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
sed -n '/^static u32 ssc_rate(/,/^}/p; /^static bool ssc_attributes_usable(/,/^}/p' "$driver"
cat <<'C'
struct ssc_sensor {
	const struct ssc_description *description;
	bool standard_sar;
};
C
sed -n '/^static int ssc_sar_detector_value(/,/^}/p; /^static int ssc_sensor_attributes(/,/^}/p' "$driver"
cat <<'C'
static void metadata(void)
{
	u8 raw[] = "\x0a\x15\x08\x00\x12\x11\x0a\x0f\x12\x0d" "sar_detector\0"
		   "\x0a\x11\x08\x02\x12\x0d\x0a\x0b\x12\x09" "sar_algo\0"
		   "\x0a\x1d\x08\x05\x12\x19\x0a\x17\x12\x15" "sns_std_sensor.proto\0"
		   "\x0a\x0f\x08\x10\x12\x0b\x0a\x09\x21\x01\0\0\0\0\0\0\0"
		   "\x0a\x08\x08\x03\x12\x04\x0a\x02\x28\x01"
		   "\x0a\x08\x08\x1e\x12\x04\x0a\x02\x28\x00";
	struct uke_ssc_attributes a = {};
	struct uke_ssc_view wire = { raw, sizeof(raw) - 1 };
	struct ssc_sensor s = {};
	const struct ssc_description *detector = NULL;

	for (unsigned i = 0; i < SSC_SENSOR_COUNT; ++i) {
		s.description = &ssc_descriptions[i];
		int ret = ssc_sensor_attributes(&s, wire, &a);
		if (!strcmp(s.description->datatype, "sar_algo")) {
			detector = s.description;
			assert(!ret && s.standard_sar && ssc_attributes_usable(detector, &a));
		} else {
			assert(ret && !s.standard_sar);
		}
	}
	assert(detector);
	s.description = detector;
	for (size_t n = 0; n < wire.size - 10; ++n) {
		s.standard_sar = true;
		assert(ssc_sensor_attributes(&s, (struct uke_ssc_view){raw, n}, &a));
		assert(!s.standard_sar);
	}
	size_t fields[] = { 10, 33, 52, wire.size - 28, wire.size - 11, wire.size - 1 };
	for (unsigned i = 0; i < sizeof(fields) / sizeof(*fields); ++i) {
		raw[fields[i]] ^= 1;
		s.standard_sar = true;
		assert(ssc_sensor_attributes(&s, wire, &a) || !ssc_attributes_usable(detector, &a));
		assert(!s.standard_sar);
		raw[fields[i]] ^= 1;
	}
	assert(!ssc_sensor_attributes(&s, wire, &a) && s.standard_sar);
}

static void decode(const u8 *raw, size_t n, u32 id, int expected)
{
	struct uke_ssc_event event = { .message = id, .payload = {raw, n} };
	s64 out = -22;
	int ret = ssc_sar_detector_value(&event, &out);

	if (expected < 0)
		assert(ret < 0 && out == -22);
	else
		assert(!ret && out == expected);
}

int main(void)
{
	const u32 patterns[] = { 0, 0x3f800000, 0x80000000, 0xbf800000, 1,
				 0x3f7fffff, 0x3f800001, 0x40000000, 0x7fc00000, 0x7f800000 };
	const u8 multi[] = {10,8,0,0,0,0,0,0,128,63,16,3};
	const u8 duplicate[] = {13,0,0,0,0,16,2,16,3};

	metadata();
	decode(multi, sizeof(multi), 1025, -1);
	decode(duplicate, sizeof(duplicate), 1025, -1);
	for (unsigned i = 0; i < sizeof(patterns) / sizeof(*patterns); ++i) {
		for (unsigned status = 0; status <= 4; ++status) {
			u32 x = patterns[i];
			u8 buf[] = {10,4,x,x >> 8,x >> 16,x >> 24,16,status};
			int expected = i < 2 && status && status <= 3 ? (int)i : -1;

			for (unsigned offset = 0; offset <= 1; ++offset) {
				if (offset)
					buf[1] = 13;
				for (size_t n = offset; n < sizeof(buf); ++n)
					decode(buf + offset, n - offset, 1025, -1);
				decode(buf + offset, sizeof(buf) - offset, 1025, expected);
				decode(buf + offset, sizeof(buf) - offset, 769, -1);
				decode(buf + offset, sizeof(buf) - offset, 1031, -1);
			}
		}
	}
	puts("PASS SAR detector metadata, packed/unpacked, status, arity, class and event gates");
}
C
} > check.c
for cc in gcc clang; do
    "$cc" -I"$src" -Wall -Werror -O2 check.c -o check
    ./check
done
