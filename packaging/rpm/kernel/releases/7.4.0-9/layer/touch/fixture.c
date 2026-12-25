// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int16_t s16;
typedef int32_t s32;
static inline u16 get_unaligned_le16(const u8 *p)
{
	return p[0] | ((u16)p[1] << 8);
}
static inline u32 get_unaligned_le32(const u8 *p)
{
	return get_unaligned_le16(p) | ((u32)get_unaligned_le16(p + 2) << 16);
}
static inline __attribute__((unused)) u64 get_unaligned_le64(const u8 *p)
{
	return get_unaligned_le32(p) | ((u64)get_unaligned_le32(p + 4) << 32);
}
#ifndef DRIVER
#include "driver.h"
int parent_decode(const u8 *, size_t, struct nvt_uke_frame *);
int parent_process(struct nvt_uke_matrix *, const struct nvt_uke_frame *,
		   u16, u16, struct nvt_uke_contacts *);
static u32 seed = 103;
static u32 next(void)
{
	seed = seed * 1664525u + 1013904223u;
	return seed;
}
static void put(u8 *p, u16 value)
{
	p[0] = value;
	p[1] = value >> 8;
}
static void check_decode(u8 *data, size_t len, int expected)
{
	struct nvt_uke_frame a = {0}, b = {0};
	assert(parent_decode(data, len, &a) == expected);
	assert(nvt_uke_decode(data, len, &b) == expected);
	assert(a.matrix_le == b.matrix_le && a.counter == b.counter && a.scan_mode == b.scan_mode);
}
int main(void)
{
	static struct nvt_uke_matrix old, new;
	struct nvt_uke_contacts a, b;
	u8 buf[NVT_UKE_FRAME_SIZE + 8];
	const int boundary[] = { -200, 0, 39, 40, 69, 70, 99, 100, 101, 510, 1520 };
	for (int i = 0; i < NVT_UKE_COLUMNS; i++)
		old.columns[i] = i * 32;
	for (int i = 0; i < NVT_UKE_ROWS; i++)
		old.rows[i] = i * 32;
	old.wet_filter_enabled = true;
	new = old;
	for (unsigned int n = 0; n < 4096; n++) {
		u8 *data = buf + n % 8, *h = data + 256;
		struct nvt_uke_frame frame;
		u16 sum = 0;
		memset(data, 0, NVT_UKE_FRAME_SIZE);
		h[0] = 0xa5;
		h[1] = 0x61;
		put(h + 2, n + 65500);
		put(h + 8, 0x4bf);
		put(h + 16, (u16)~0x4bf);
		put(h + 18, 0xffff);
		h[24] = n % 2 ? 2 : 4;
		h[48] = 60;
		h[49] = 40;
		h[56] = 3;
		if (n >= 160) {
			for (int i = 0; i < NVT_UKE_NODES; i++) {
				u16 value = 0;
				if (n % 4 == 0)
					value = next() >> 16;
				else if (n % 4 == 1)
					value = 65535;
				else if (n % 4 == 2 || (i >= 151 && i <= 154))
					value = boundary[n % (sizeof(boundary)/sizeof(boundary[0]))];
				put(h + 64 + i * 2, value);
			}
		}
		for (int i = 0; i < 0x4bf * 4; i += 2)
			sum += get_unaligned_le16(h + 20 + i);
		put(h + 4, -sum);
		put(h + 12, ~(u16)-sum);
		check_decode(data, NVT_UKE_FRAME_SIZE, 0);
		assert(!nvt_uke_decode(data, NVT_UKE_FRAME_SIZE, &frame));
		assert(!parent_process(&old, &frame, 3200, 2136, &a));
		assert(!nvt_uke_matrix_process(&new, &frame, 3200, 2136, &b));
		assert(!memcmp(&a, &b, sizeof(a)));
		assert(!memcmp(old.reference, new.reference, sizeof(old.reference)));
		assert(!memcmp(old.delta, new.delta, sizeof(old.delta)));
		assert(!memcmp(&old.wet, &new.wet, sizeof(old.wet)));
		assert(old.quiet == new.quiet && old.samples == new.samples);
		h[20 + 0x4bf * 4 - 1 - n % 4] ^= 1 << (n % 8);
		check_decode(data, NVT_UKE_FRAME_SIZE, -EILSEQ);
		h[16] ^= 1;
		check_decode(data, NVT_UKE_FRAME_SIZE, -EBADMSG);
		check_decode(data, NVT_UKE_FRAME_SIZE - 1, -EINVAL);
	}
	puts("NT36532 parent equivalence passed for 4096 scans and 12288 damaged or short frames");
}
#endif
