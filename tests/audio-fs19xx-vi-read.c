/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>

#include "uke-fs19xx-vi-read.h"

int main(void)
{
	static const uke_rb_u8 format[32] = {
		1, 0, 0, 0, 0, 0x10, 0, 9, 16, 0, 0, 0, 0x80, 0xbb, 0, 0,
		32, 0, 1, 1, 32, 0, 31, 0, 1, 0, 4, 0, 48, 49, 50, 51,
	};
	static const uke_rb_u8 completion[56] = {
		0, 0, 0, 0, 0x40, 0x23, 0x01, 0, 2, 0, 0, 0, 17, 0, 0, 0,
		0x00, 0x10, 0, 0, 0x39, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0x80,
		7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0,
	};
	struct uke_vi_read req = {
		.endpoint = 0x6f00, .port = 0x10000005, .token = 2,
		.address_low = 0x12340, .address_high = 2, .map_handle = 17,
		.capacity = 4096,
	};
	struct uke_rb_envelope h = {
		.header_words = 6, .packet_bytes = 56, .source_domain = 2,
		.destination_domain = 3, .source_port = 0x6f00,
		.destination_port = 0x10000005, .token = 1, .opcode = 0x06001000,
	};
	uke_rb_u8 data[60];
	const unsigned int bad_format_bytes[] = { 0, 5, 8, 12, 16, 18, 19, 20, 22, 24, 26, 29 };
	const unsigned int bad_reply_bytes[] = { 4, 8, 12, 16, 18, 28, 40, 44, 48, 52 };

	assert(uke_vi_check_format(&h, &req, format, sizeof(format)) == -ENOENT);
	req.token = h.token;
	assert(uke_vi_check_format(&h, &req, format, sizeof(format)) == 0);
	memcpy(data, format, sizeof(format));
	data[8] = 20;
	assert(uke_vi_check_format(&h, &req, data, sizeof(format)) == 0);
	for (size_t i = 0; i < sizeof(bad_format_bytes) / sizeof(bad_format_bytes[0]); i++) {
		memcpy(data, format, sizeof(format));
		data[bad_format_bytes[i]] ^= 1;
		assert(uke_vi_check_format(&h, &req, data, sizeof(format)) == -EPROTO);
	}

	req.token = h.token = 2;
	h.opcode = 0x05001005;
	h.packet_bytes = 80;
	assert(uke_vi_read_frames(&h, &req, true, completion, sizeof(completion)) == 256);
	assert(uke_vi_read_frames(&h, &req, false, completion, sizeof(completion)) == -ENODATA);
	for (size_t n = 0; n < sizeof(completion); n++)
		assert(uke_vi_read_frames(&h, &req, true, completion, n) == -EPROTO);
	memcpy(data, completion, sizeof(completion));
	memset(data + sizeof(completion), 0, sizeof(data) - sizeof(completion));
	h.packet_bytes = 84;
	assert(uke_vi_read_frames(&h, &req, true, data, sizeof(data)) == -EPROTO);
	h.packet_bytes = 80;
	for (size_t i = 0; i < sizeof(bad_reply_bytes) / sizeof(bad_reply_bytes[0]); i++) {
		memcpy(data, completion, sizeof(completion));
		data[bad_reply_bytes[i]] ^= 1;
		assert(uke_vi_read_frames(&h, &req, true, data, sizeof(completion)) == -EPROTO);
	}
	memcpy(data, completion, sizeof(completion));
	data[36] = 1;
	assert(uke_vi_read_frames(&h, &req, true, data, sizeof(completion)) == -EIO);
	memcpy(data, completion, sizeof(completion));
	uke_rb_put(data + 16, 0);
	uke_rb_put(data + 32, 0);
	assert(uke_vi_read_frames(&h, &req, true, data, sizeof(completion)) == -ENODATA);
	h.source_port++;
	assert(uke_vi_read_frames(&h, &req, true, completion, sizeof(completion)) == -ENOENT);
	h.source_port--;
	h.token--;
	assert(uke_vi_read_frames(&h, &req, true, completion, sizeof(completion)) == -ENOENT);
	h.token++;
	h.header_words--;
	assert(uke_vi_read_frames(&h, &req, true, completion, sizeof(completion)) == -EPROTO);
	puts("FS19xx VI: exact 56-byte ADSP response, registered format and map/frame bounds passed.");
	return 0;
}
