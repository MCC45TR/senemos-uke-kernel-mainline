/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>

#include "uke-eva-hfi.h"

static void init_packet(uke_eva_u8 *packet, size_t size)
{
	static const uke_eva_u8 header[] = { 0, 4, 0, 0, 0x40, 0x10, 1, 4 };

	memset(packet, 0xa5, size);
	memcpy(packet, header, sizeof(header));
}

static void check_source(uke_eva_u32 width, uke_eva_u32 height,
			 uke_eva_u32 stride, uke_eva_u32 y_bytes,
			 uke_eva_u32 uv_bytes)
{
	const uke_eva_u32 source[] = {
		width, height, 2, 0, stride, 0, stride, 0, y_bytes, 0, uv_bytes,
	};
	uke_eva_u8 packet[1032], original[sizeof(packet)];
	struct uke_eva_dme_nv12_layout layout;
	size_t i;

	init_packet(packet, sizeof(packet));
	memcpy(original, packet, sizeof(packet));
	assert(uke_eva_dme_nv12_source(packet, sizeof(packet), width, height,
				       &layout) == 0);

	assert(layout.stride == stride);
	assert(layout.y_bytes == y_bytes);
	assert(layout.uv_bytes == uv_bytes);
	assert(layout.total_bytes == y_bytes + uv_bytes);
	assert(!memcmp(packet, original, 0x2c));
	for (i = 0; i < sizeof(source); i++)
		assert(packet[0x2c + i] == (uke_eva_u8)(source[i / 4] >> (8 * (i % 4))));
	assert(!memcmp(packet + 0x58, original + 0x58, sizeof(packet) - 0x58));
}

static void check_rejected(uke_eva_u32 width, uke_eva_u32 height, size_t capacity,
			   int corrupt_offset, int expected)
{
	uke_eva_u8 packet[1024], original[sizeof(packet)];
	struct uke_eva_dme_nv12_layout layout = { 21, 22, 23, 24 };

	init_packet(packet, sizeof(packet));
	if (corrupt_offset >= 0)
		packet[corrupt_offset] ^= 0x80;
	memcpy(original, packet, sizeof(packet));
	assert(uke_eva_dme_nv12_source(packet, capacity, width, height,
				       &layout) == expected);
	assert(!memcmp(packet, original, sizeof(packet)));
	assert(layout.stride == 21 && layout.y_bytes == 22 &&
	       layout.uv_bytes == 23 && layout.total_bytes == 24);
}

int main(void)
{
	uke_eva_u8 packet[1024];
	struct uke_eva_dme_nv12_layout layout;

	check_source(3840, 2160, 3840, 8355840, 4177920);
	check_source(1920, 1080, 1920, 2088960, 1044480);
	check_source(321, 193, 384, 86016, 43008);
	check_source(128, 32, 128, 4096, 2048);
	check_source(1, 1, 128, 4096, 2048);
	check_source(128, 22369600, 128, 2863308800U, 1431654400U);
	check_rejected(0, 2160, sizeof(packet), -1, -EINVAL);
	check_rejected(3840, 0, sizeof(packet), -1, -EINVAL);
	check_rejected(3840, 2160, 7, -1, -EMSGSIZE);
	check_rejected(3840, 2160, sizeof(packet) - 1, -1, -EMSGSIZE);
	check_rejected(3840, 2160, sizeof(packet), 0, -EPROTO);
	check_rejected(3840, 2160, sizeof(packet), 4, -EPROTO);
	check_rejected(UINT32_MAX, 32, sizeof(packet), -1, -ERANGE);
	check_rejected(128, UINT32_MAX, sizeof(packet), -1, -ERANGE);
	check_rejected(131072, 32768, sizeof(packet), -1, -ERANGE);
	check_rejected(128, 22369601, sizeof(packet), -1, -ERANGE);
	assert(uke_eva_dme_nv12_source(NULL, sizeof(packet), 3840, 2160,
				       &layout) == -EINVAL);
	assert(uke_eva_dme_nv12_source(packet, sizeof(packet), 3840, 2160,
				       NULL) == -EINVAL);

	puts("Six NV12 source layouts and 12 rejection cases passed");
	return 0;
}
