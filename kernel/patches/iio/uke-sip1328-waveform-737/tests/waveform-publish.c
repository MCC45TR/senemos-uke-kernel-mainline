#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "uke-ssc-protocol.h"

#define S32_MIN INT32_MIN
#define S32_MAX INT32_MAX
#define SSC_FLICKER_WAVE_SCAN_VALUES 128
#define SSC_FLICKER_WAVE_SCALE 1000

#include "waveform-scan.inc"

struct iio_dev {
	unsigned int pushes;
	union ssc_flicker_wave_scan received;
};

struct ssc_sensor {
	union ssc_flicker_wave_scan *wave_scan;
	struct iio_dev *iio;
	u64 wave_ticks;
	bool waveform_buffer, registered, ready, stream_active, buffer_fault;
};

static s64 iio_get_time_ns(struct iio_dev *iio)
{
	(void)iio;
	return 12345;
}

static int iio_push_to_buffers_with_ts(struct iio_dev *iio, const u8 *data,
				       size_t size, s64 timestamp)
{
	const size_t fields_end = offsetof(union ssc_flicker_wave_scan, fields.ticks) + sizeof(u64);

	assert(fields_end == 536 && size == sizeof(iio->received) && size == 1024);
	memcpy(iio->received.storage, data, size);
	memcpy(iio->received.storage + fields_end, &timestamp, sizeof(timestamp));
	iio->pushes++;
	return 0;
}

#include "waveform-publish.inc"

int main(void)
{
	u8 payload[] = {8, 1, 16, 0, 24, 0, 34, 8, 0, 0, 0x80, 0x3f, 0, 0, 0, 0xc0};
	struct uke_ssc_event event = { .message = 769, .ticks = 100,
		.payload = {payload, sizeof(payload)} };
	union ssc_flicker_wave_scan row;
	struct iio_dev output = {};
	struct ssc_sensor s = {
		.wave_scan = &row, .iio = &output,
		.registered = true, .ready = true, .stream_active = true,
	};
	s64 timestamp;

	assert(offsetof(union ssc_flicker_wave_scan, fields.count) == 512);
	assert(offsetof(union ssc_flicker_wave_scan, fields.status) == 524);
	assert(offsetof(union ssc_flicker_wave_scan, fields.ticks) == 528);
	memset(&row, 0xa5, sizeof(row));

	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 0 && !s.wave_ticks);
	s.waveform_buffer = true;
	s.buffer_fault = true;
	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 0 && !s.wave_ticks);
	s.buffer_fault = false;
	s.stream_active = false;
	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 0 && !s.wave_ticks);
	s.stream_active = true;

	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 1 && s.wave_ticks == 100);
	assert(output.received.fields.count == 2 && output.received.fields.status == 0);
	assert(output.received.fields.hardware == 1 && output.received.fields.clear_buffer == 0);
	assert(output.received.fields.ticks == 100);
	assert(output.received.fields.values[0] == 1000 && output.received.fields.values[1] == -2000);
	for (unsigned int i = 2; i < SSC_FLICKER_WAVE_SCAN_VALUES; i++)
		assert(output.received.fields.values[i] == 0);
	memcpy(&timestamp, output.received.storage + 536, sizeof(timestamp));
	assert(timestamp == 12345);
	for (unsigned int i = 544; i < sizeof(output.received); i++)
		assert(output.received.storage[i] == 0);

	ssc_publish_flicker_wave(&s, &event);
	event.ticks--;
	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 1 && s.wave_ticks == 100);

	event.ticks = 101;
	payload[10] = 0x80;
	payload[11] = 0x7f;
	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 1 && s.wave_ticks == 100);
	payload[11] = 0x3f;
	ssc_publish_flicker_wave(&s, &event);
	assert(output.pushes == 2 && s.wave_ticks == 101);
	puts("Waveform data path checked opted-in capture, fault and ownership refusal, stale and malformed events, status zero, exact scan fields and zero padding.");
	return 0;
}
