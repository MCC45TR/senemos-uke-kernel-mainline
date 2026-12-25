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
	bool standard_sar, ready, stream_active, color_zero;
	u64 ticks, last_color_tick;
	struct uke_ssc_attributes attributes;
	struct ssc_controller *controller;
	struct { int tick, malformed, quality; } stats;
};
struct ssc_controller { struct ssc_sensor *pending_sensor; int pending, pending_command; u32 sar_frame[16]; u64 sar_ticks; u32 sar_algo_frame[3]; u64 sar_algo_ticks; };
#define trace_uke_ssc_motion_enabled() 0
#define trace_uke_ssc_motion(...) ((void)0)
#define ssc_feature_event(...) (-EOPNOTSUPP)
#define ssc_sample_channels(d) ((d)->dimensions)
#define SSC_SAMPLE_MAX 16
C
sed -n '/^static int ssc_sample_values(/,/^}/p; /^static bool ssc_report_valid(/,/^}/p; /^static bool ssc_sar_physical(/,/^}/p; /^static int ssc_sar_standard(/,/^}/p; /^static int ssc_sensor_attributes(/,/^}/p' "$driver"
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
	struct ssc_controller c = {};
	struct ssc_sensor s = {.controller=&c};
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
	u8 std[16] = {10, 12, 0, 0, 128, 63, [14]=16, [15]=3};
	u8 phy[] = {8,1,24,3};
	s64 out[SSC_SAMPLE_MAX] = {-1};
	struct uke_ssc_event e = { .message = 1025, .payload = {std,sizeof(std)}, .ticks=11 };
	s.attributes = a;
	assert(!ssc_report_valid(&s, &e, out));
	s.ready = true;
	s.ticks = 11;
	assert(!ssc_report_valid(&s, &e, out));
	assert(s.stats.tick == 1 && out[0] == -1);
	e.ticks++;
	assert(ssc_report_valid(&s, &e, out) && out[0] == 1);
	assert(c.sar_algo_ticks==e.ticks && c.sar_ticks==0);
	assert(!memcmp(std+2, c.sar_algo_frame, sizeof(c.sar_algo_frame)));
	std[15] = 0;
	assert(!ssc_report_valid(&s, &e, out) && s.stats.quality == 1);
	std[15] = 3;
	std[2] = 1;
	assert(!ssc_report_valid(&s, &e, out) && s.stats.malformed == 1);
	std[2] = 0;
	e.payload = (struct uke_ssc_view){phy,sizeof(phy)};
	e.message = 769;
	assert(!ssc_report_valid(&s, &e, out));
	e.message = 1031;
	assert(!ssc_report_valid(&s, &e, out));
	s.standard_sar = false;
	assert(!ssc_report_valid(&s, &e, out));
	e.message = 769;
	assert(ssc_report_valid(&s, &e, out));
	s.attributes.stream_type = 0;
	assert(!ssc_report_valid(&s, &e, out));
	e.message = 1031;
	assert(ssc_report_valid(&s, &e, out));
	e.message = 1025;
	e.payload = (struct uke_ssc_view){std,sizeof(std)};
	assert(!ssc_report_valid(&s, &e, out));
	puts("PASS SAR 769, 1031, 1025 routing, monotonic ticks and invalid event counters");
}

static void decode(const u8 *raw, size_t n, u32 id, int expected)
{
	struct uke_ssc_event event = { .message = id, .payload = {raw, n} };
	s64 out = -22;
	struct ssc_controller c = {};
	struct ssc_sensor detector = { .standard_sar=true, .controller=&c };
	int ret = ssc_sar_standard(&detector, &event, &out);

	if (expected == -22)
		assert(ret < 0 && out == -22);
	else
		assert(!ret && out == expected);
}

static void physical(void)
{
	u8 raw[68] = {10,64,0,0,128,63,[64]=128,[65]=191,[66]=16,[67]=3};
	struct ssc_controller c = {};
	struct ssc_sensor s = {.ready=true, .controller=&c};
	struct uke_ssc_event e = {.message=1025, .ticks=100, .payload={raw, sizeof(raw)}};
	s64 out[SSC_SAMPLE_MAX] = {};

	for (unsigned i=0; i<SSC_SENSOR_COUNT; i++)
		if (!strcmp(ssc_descriptions[i].datatype,"sar_sensor"))
			s.description=&ssc_descriptions[i];
	assert(s.description && !ssc_report_valid(&s,&e,out));
	strcpy(s.attributes.name,"semtech_sx937x_0");
	assert(!ssc_report_valid(&s,&e,out));
	s.attributes.physical=true;
	assert(ssc_report_valid(&s,&e,out) && out[0]==1 && c.sar_ticks==100);
	assert(!memcmp(&raw[2], c.sar_frame, sizeof(c.sar_frame)));
	e.ticks++;
	raw[67]=0;
	assert(!ssc_report_valid(&s,&e,out));
	raw[67]=3;
	raw[2]=1;
	assert(!ssc_report_valid(&s,&e,out));
	raw[2]=0;
	s.attributes.stream_type=1;
	assert(!ssc_report_valid(&s,&e,out));
	s.attributes.stream_type=0;
	for (size_t i=0; i<sizeof(raw); i++) {
		e.payload.size=i;
		assert(!ssc_report_valid(&s,&e,out));
	}
	assert(c.sar_ticks==100);
	puts("PASS SX937x raw report, 16 words, timestamps, metadata and arity");
}

int main(void)
{
	const u32 patterns[] = { 0, 0x3f800000, 0x80000000, 0xbf800000, 1,
				 0x3f7fffff, 0x3f800001, 0x40000000, 0x7fc00000, 0x7f800000,
				 0x459cd800, 0x4f000000, 0xff800000 };
	const int codes[] = { 0, 1, 0, -1, -22, -22, -22, 2, -22, -22, 5019, -22, -22 };
	const u8 single[] = {10,4,0,216,156,69,16,3};
	const u8 bad_tail[] = {10,12,0,0,128,63,0,0,0,0,0,0,128,127,16,3};
	const u8 multi[] = {10,8,0,0,0,0,0,0,128,63,16,3};
	const u8 duplicate[] = {13,0,0,0,0,16,2,16,3};

	metadata();
	physical();
	decode(single, sizeof(single), 1025, -22);
	decode(bad_tail, sizeof(bad_tail), 1025, -22);
	decode(multi, sizeof(multi), 1025, -22);
	decode(duplicate, sizeof(duplicate), 1025, -22);
	for (unsigned i = 0; i < sizeof(patterns) / sizeof(*patterns); ++i) {
		for (unsigned status = 0; status <= 4; ++status) {
			u32 x = patterns[i];
			u8 buf[16] = {10,12,x,x >> 8,x >> 16,x >> 24,[14]=16,[15]=status};
			int expected = status && status <= 3 ? codes[i] : -22;

			for (unsigned offset = 0; offset <= 1; ++offset) {
				if (offset) {

					u8 mixed[17] = {13,x,x>>8,x>>16,x>>24,10,8,[15]=16,[16]=status};

					decode(mixed, sizeof(mixed), 1025, expected);
					continue;
				}
				for (size_t n = offset; n < sizeof(buf); ++n)
					decode(buf + offset, n - offset, 1025, -22);
				decode(buf + offset, sizeof(buf) - offset, 1025, expected);
				decode(buf + offset, sizeof(buf) - offset, 769, -22);
				decode(buf + offset, sizeof(buf) - offset, 1031, -22);
			}
		}
	}
	puts("PASS SAR detector metadata, exact three-word packed/mixed, status, arity, raw code and event gates");
}
C
} > check.c
for cc in gcc clang; do
    "$cc" -I"$src" -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c check.c -o check.o
    gcc -fsanitize=undefined check.o -o check
    ./check
done
