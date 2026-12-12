/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "uke-fs19xx-vi-read.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
typedef int32_t s32;
typedef uint16_t __le16;
typedef uint32_t __le32;

#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))

#include "actual-layout-types.inc"

struct uke_vi_session {
	const u8 *buffer;
	bool attempted;
	int port;
	unsigned int address;
};

static const struct uke_vi_read transaction = {
	.endpoint = 0x6f00, .port = 17, .token = 6,
	.address_low = 0x4000, .address_high = 1, .map_handle = 0x82,
	.capacity = UKE_VI_PROBE_BYTES,
};
static unsigned int transport_calls;
static u8 completion[UKE_VI_DONE_BYTES];
static enum uke_vi_pcm_layout reply_layout;

static uint32_t get_unaligned_le32(const u8 *word)
{
	return uke_rb_word(word);
}

static uint16_t get_unaligned_le16(const u8 *word)
{
	return (uint16_t)(word[0] | ((uint16_t)word[1] << 8));
}

static void put_word(u8 *data, uint32_t value)
{
	for (unsigned int i = 0; i < 4; i++)
		data[i] = (u8)(value >> (8 * i));
}

static struct uke_rb_envelope header(unsigned int opcode, unsigned int length)
{
	return (struct uke_rb_envelope) {
		.header_words = 6, .packet_bytes = 24 + length,
		.source_domain = 2, .destination_domain = 3,
		.source_port = transaction.endpoint, .destination_port = transaction.port,
		.token = transaction.token, .opcode = opcode,
	};
}

static int uke_vi_port_map(int port, unsigned int address)
{
	assert(port == 1 && address == transaction.address_low && transport_calls++ == 0);
	return 0;
}

static int uke_vi_port_register_format(int port)
{
	assert(port == 1 && transport_calls++ == 1);
	return 0;
}

static int uke_vi_port_start(int port)
{
	assert(port == 1 && transport_calls++ == 2);
	return 0;
}

static int uke_vi_port_read(int port, enum uke_vi_pcm_layout *layout)
{
	struct uke_rb_envelope h = header(UKE_VI_READ_DONE, UKE_VI_DONE_BYTES);
	int ret;

	assert(port == 1 && transport_calls++ == 3);
	ret = uke_vi_read_frames(&h, &transaction, reply_layout != UKE_VI_PCM_NONE,
				 completion, sizeof(completion));
	if (ret > 0)
		*layout = reply_layout;
	return ret;
}

#include "actual-layout-sample.inc"

enum {
	DSP_FRAMES = 5,
	SAMPLES_PER_DSP_FRAME = 48,
	PCM_FRAMES = DSP_FRAMES * SAMPLES_PER_DSP_FRAME,
	PCM_BYTES = PCM_FRAMES * UKE_VI_FRAME_BYTES,
	PLANE_CHUNK_BYTES = SAMPLES_PER_DSP_FRAME * sizeof(__le32),
};

static const uint32_t packed_format[] = {
	1, 0x09001011, 16, 48000, 0x02010020, 0x001f0020, 0x00040001, 0x33323130,
};

static void check_format_admission(void)
{
	struct uke_rb_envelope h = header(UKE_VI_FORMAT_EVENT, UKE_VI_FORMAT_BYTES);
	enum uke_vi_pcm_layout layout = UKE_VI_PCM_NONE;
	u8 format[UKE_VI_FORMAT_BYTES];

	for (unsigned int i = 0; i < sizeof(packed_format) / sizeof(*packed_format); i++)
		put_word(format + i * 4, packed_format[i]);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == 0);
	assert(layout == UKE_VI_PCM_DEINTERLEAVED_PACKED);
	reply_layout = layout;
	put_word(format + 8, 20);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -EPROTO);
	put_word(format + 8, 16);
	h.token--;
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -ENOENT);
	h.token++;
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format) - 1, &layout) == -EPROTO);
	put_word(format + 4, 0x09001000);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -EPROTO);
	put_word(format + 16, 0x01010020);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == 0);
	assert(layout == UKE_VI_PCM_INTERLEAVED);
	put_word(format + 8, 20);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == 0);
	put_word(format + 8, 16);
	put_word(format + 4, 0x09001011);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -EPROTO);
	put_word(format + 16, 0x03010020);
	assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -EPROTO);
	put_word(format + 16, 0x02010020);
	for (unsigned int i = 0; i < sizeof(packed_format) / sizeof(*packed_format); i++) {
		format[4 * i] ^= 0x80;
		assert(uke_vi_check_format(&h, &transaction, format, sizeof(format), &layout) == -EPROTO);
		format[4 * i] ^= 0x80;
	}
}

static int low_word(unsigned int lane, unsigned int sample)
{
	return (int)lane * 1000 - 2000 + (int)sample;
}

static int high_word(unsigned int lane, unsigned int sample)
{
	return (int)lane * 1500 - 2500 - (int)sample;
}

static uint32_t packed_word(unsigned int lane, unsigned int sample)
{
	return (uint16_t)low_word(lane, sample) | ((uint32_t)(uint16_t)high_word(lane, sample) << 16);
}

/* Mirror the fitted producer's move-and-append operation per DSP frame. */
static void fill_planar(u8 *buffer)
{
	for (unsigned int block = 0; block < DSP_FRAMES; block++) {
		unsigned int old_stride = block * PLANE_CHUNK_BYTES;
		unsigned int new_stride = old_stride + PLANE_CHUNK_BYTES;

		for (unsigned int lane = UKE_VI_CHANNELS; lane > 0; lane--)
			memmove(buffer + (lane - 1) * new_stride,
				buffer + (lane - 1) * old_stride, old_stride);
		for (unsigned int lane = 0; lane < UKE_VI_CHANNELS; lane++)
			for (unsigned int s = 0; s < SAMPLES_PER_DSP_FRAME; s++)
				put_word(buffer + lane * new_stride + old_stride + s * 4,
					 packed_word(lane, block * SAMPLES_PER_DSP_FRAME + s));
	}
}

static int sample(const u8 *buffer, struct uke_vi_snapshot *snapshot, bool halfwords)
{
	struct uke_vi_session session = {
		.buffer = buffer, .port = 1, .address = transaction.address_low,
	};
	int ret;

	transport_calls = 0;
	ret = uke_vi_session_sample(&session, snapshot, halfwords);
	assert(transport_calls == 4 && session.attempted);
	assert(uke_vi_session_sample(&session, snapshot, halfwords) == -EALREADY);
	return ret;
}

static void check_stats(const u8 *buffer)
{
	struct uke_vi_snapshot snapshot = {};

	assert(sample(buffer, &snapshot, false) == 0 && snapshot.frames == PCM_FRAMES);
	for (unsigned int lane = 0; lane < UKE_VI_CHANNELS; lane++) {
		assert(snapshot.minimum[lane] == (s32)packed_word(lane, PCM_FRAMES - 1));
		assert(snapshot.maximum[lane] == (s32)packed_word(lane, 0));
	}

	assert(sample(buffer, &snapshot, true) == 0 && snapshot.frames == PCM_FRAMES);
	for (unsigned int lane = 0; lane < UKE_VI_CHANNELS; lane++) {
		struct uke_vi_word_stats expected = {};
		const struct uke_vi_word_stats *actual = &snapshot.words[lane];

		for (unsigned int s = 0; s < PCM_FRAMES; s++) {
			int values[] = { low_word(lane, s), high_word(lane, s) };

			for (unsigned int j = 0; j < UKE_VI_HALVES; j++) {
				struct uke_vi_halfword_stats *half = &expected.half[j];
				int value = values[j];
				unsigned int magnitude = value < 0 ? -value : value;

				half->positive += value > 0;
				half->negative += value < 0;
				if (magnitude > half->peak)
					half->peak = magnitude;
			}
			if (values[0] && values[1]) {
				expected.agree += (values[0] < 0) == (values[1] < 0);
				expected.oppose += (values[0] < 0) != (values[1] < 0);
			}
		}
		assert(memcmp(actual, &expected, sizeof(expected)) == 0);
	}
}

int main(void)
{
	struct uke_vi_snapshot snapshot = {};
	u8 plane[PCM_BYTES + 1], interleaved[PCM_BYTES + 1];
	u8 *planar_data = plane + 1, *interleaved_data = interleaved + 1;

	check_format_admission();
	put_word(completion + 4, transaction.address_low);
	put_word(completion + 8, transaction.address_high);
	put_word(completion + 12, transaction.map_handle);
	put_word(completion + 16, PCM_BYTES);
	put_word(completion + 32, DSP_FRAMES);
	_Static_assert(UKE_VI_PROBE_BYTES == PCM_BYTES, "per-channel length");
	_Static_assert(UKE_VI_MAX_READ_BYTES == 4096, "DMA mapping size");
	_Static_assert(UKE_VI_PROBE_BLOCKS == DSP_FRAMES, "group count");
	/* NULL would expose a premature DMA access on refusal. */
	for (unsigned int len = 16; len <= 4096; len += 16) {
		if (len == PCM_BYTES)
			continue;
		put_word(completion + 16, len);
		assert(sample(NULL, &snapshot, true) == -EPROTO);
	}
	put_word(completion + 16, PCM_BYTES);
	for (unsigned int blocks = 0; blocks <= PCM_FRAMES; blocks++) {
		if (blocks == DSP_FRAMES)
			continue;
		put_word(completion + 32, blocks);
		assert(sample(NULL, &snapshot, true) == -EPROTO);
	}
	put_word(completion + 32, DSP_FRAMES);

	fill_planar(planar_data);
	check_stats(planar_data);
	reply_layout = UKE_VI_PCM_INTERLEAVED;
	assert(sample(planar_data, &snapshot, false) == 0);
	assert(snapshot.minimum[1] != (s32)packed_word(1, PCM_FRAMES - 1));
	for (unsigned int s = 0; s < PCM_FRAMES; s++)
		for (unsigned int lane = 0; lane < UKE_VI_CHANNELS; lane++)
			put_word(interleaved_data + s * UKE_VI_FRAME_BYTES + lane * 4,
				 packed_word(lane, s));
	check_stats(interleaved_data);

	reply_layout = UKE_VI_PCM_NONE;
	assert(sample(NULL, &snapshot, false) == -ENODATA);
	reply_layout = UKE_VI_PCM_DEINTERLEAVED_PACKED;
	put_word(completion + 16, PCM_BYTES + 4);
	assert(sample(NULL, &snapshot, true) == -EPROTO);
	put_word(completion + 16, PCM_BYTES);
	put_word(completion + 36, 1);
	assert(sample(NULL, &snapshot, true) == -EIO);
	puts("The fitted five-DSP-frame packed planes and legacy interleaved data preserve all four lanes.");
	return 0;
}
