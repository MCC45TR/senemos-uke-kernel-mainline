#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "uke-ssc-protocol.h"

static const u8 required[] = {0x08, 0xac, 0x02, 0x10, 0, 0x18, 0};
static const u8 one[] = {0, 0, 0x80, 0x3f};
static const u8 minus_two[] = {0, 0, 0, 0xc0};

static size_t packed_wave(u8 *wire, unsigned int samples)
{
	size_t offset = sizeof(required);
	unsigned int i, bytes = samples * 4;

	memcpy(wire, required, sizeof(required));
	wire[offset++] = 0x22;
	if (bytes >= 128)
		wire[offset++] = (u8)(bytes | 0x80);
	wire[offset++] = bytes >= 128 ? bytes >> 7 : bytes;
	for (i = 0; i < samples; i++) {
		memcpy(wire + offset, i % 2 ? minus_two : one, 4);
		offset += 4;
	}
	return offset;
}

static int decode(const u8 *wire, size_t length, struct uke_ssc_flicker_wave *wave)
{
	return uke_ssc_decode_flicker_wave((struct uke_ssc_view){wire, length}, wave);
}

static void reject(const u8 *wire, size_t length, int expected)
{
	struct uke_ssc_flicker_wave wave, sentinel;

	memset(&wave, 0xa5, sizeof(wave));
	memset(&sentinel, 0xa5, sizeof(sentinel));
	assert(decode(wire, length, &wave) == expected);
	assert(memcmp(&wave, &sentinel, sizeof(wave)) == 0);
}

int main(void)
{
	struct uke_ssc_flicker_wave wave;
	u8 wire[600];
	size_t length;
	unsigned int boundary;
	const u8 mixed[] = {0x18, 3, 0x25, 0, 0, 0x80, 0x3f, 0x08,
		0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01,
		0x10, 1, 0x22, 4, 0, 0, 0, 0xc0, 0x29, 0, 0, 0, 0, 0, 0, 0, 0};
	const u8 bad_int32[] = {0x08, 0x80, 0x80, 0x80, 0x80, 0x08, 0x10, 0,
		0x18, 3, 0x25, 0, 0, 0x80, 0x3f};

	for (boundary = 60; boundary <= 61; boundary++) {
		length = packed_wave(wire, boundary);
		assert(decode(wire, length, &wave) == 0);
		assert(wave.count == boundary && wave.status == 0);
		assert(wave.flicker_hw == 300 && wave.clear_buffer == 0);
		assert(wave.sample[0] == 0x3f800000 && wave.sample[1] == 0xc0000000);
		for (size_t truncated = 0; truncated < length; truncated++)
			reject(wire, truncated, -EBADMSG);
	}

	assert(decode(mixed, sizeof(mixed), &wave) == 0);
	assert(wave.count == 2 && wave.status == 3 && wave.flicker_hw == -1);
	assert(wave.clear_buffer == 1 && wave.sample[1] == 0xc0000000);
	assert(decode(wire, packed_wave(wire, 120), &wave) == 0);
	assert(wave.count == 120);
	reject(wire, packed_wave(wire, 121), -EBADMSG);
	reject(wire, packed_wave(wire, 0), -EBADMSG);
	reject(bad_int32, sizeof(bad_int32), -EBADMSG);
	reject(NULL, 0, -EINVAL);

	length = packed_wave(wire, 1);
	wire[length - 2] = 0x80;
	wire[length - 1] = 0x7f;
	reject(wire, length, -EBADMSG);

	length = packed_wave(wire, 60);
	wire[sizeof(required) + 1] ^= 1;
	reject(wire, length, -EBADMSG);
	length = packed_wave(wire, 1);
	wire[sizeof(required) - 1] = 4;
	reject(wire, length, -EBADMSG);
	length = packed_wave(wire, 2);
	wire[length] = 0x10;
	wire[length + 1] = 0;
	reject(wire, length + 2, -EBADMSG);

	printf("Waveform parser accepted both fitted packet counts, mixed float encodings, status 0 and all 120 samples. Every truncation and malformed fixture preserved its output.\n");
	return 0;
}
