/* SPDX-License-Identifier: MIT */
#ifndef UKE_O82_HDR_FORMAT_H
#define UKE_O82_HDR_FORMAT_H

/* Private, locally generated color data; all integers are little-endian. */
#define O82_HDR_MAGIC "O82HDR10"
#define O82_HDR_VERSION 1
#define O82_HDR_HEADER_SIZE 64
#define O82_HDR_IGC_ENTRIES 257
#define O82_HDR_GAMUT_ENTRIES 4913
#define O82_HDR_GC_ENTRIES 1024
#define O82_HDR_PAYLOAD_SIZE ((2 * O82_HDR_IGC_ENTRIES + O82_HDR_GAMUT_ENTRIES + O82_HDR_GC_ENTRIES) * 3 * 2)
#define O82_HDR_FILE_SIZE (O82_HDR_HEADER_SIZE + O82_HDR_PAYLOAD_SIZE)
/* Exact O82 OEM DT nominal values, not measured luminance or an HBM request. */
#define O82_HDR_NOMINAL_PEAK_NITS 420
#define O82_HDR_NOMINAL_BLACK_10000 3230
#include <drm/uke-o82-edid.h>

static inline unsigned int o82_hdr_u16(const unsigned char *p)
{
	return p[0] | ((unsigned int)p[1] << 8);
}

static inline unsigned int o82_hdr_u32(const unsigned char *p)
{
	return o82_hdr_u16(p) | (o82_hdr_u16(p + 2) << 16);
}

static inline unsigned int o82_hdr_crc32(const unsigned char *data, unsigned long length)
{
	unsigned int crc = 0xffffffff, bit;
	unsigned long at;

	for (at = 0; at < length; at++) {
		crc ^= data[at];
		for (bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1)));
	}
	return ~crc;
}

static inline int o82_hdr_valid(const unsigned char *data, unsigned long length,
		unsigned int panel)
{
	static const unsigned char hashes[2][32] = {
		{0xbd,0x88,0xeb,0x94,0x13,0x4e,0x5f,0x62,0xc0,0x5e,0xeb,0xaa,0x0a,0x9e,0x4b,0x52,
		 0x67,0x96,0x83,0x63,0xf7,0x2f,0x44,0x00,0x18,0xb9,0x8a,0x15,0xd1,0xbd,0x91,0x22},
		{0x2b,0x64,0x42,0xce,0x0e,0x8f,0xef,0x6d,0x1b,0x00,0x8c,0xde,0xca,0x38,0x38,0x45,
		 0x02,0x82,0x86,0x8d,0x38,0x5f,0x6e,0x30,0x56,0xc0,0xa4,0xce,0x2b,0x89,0x49,0xd8},
	};
	unsigned int at, curve, channel, i, previous, value;
	const unsigned char *p;

	if (!data || length != O82_HDR_FILE_SIZE || (panel != 0x36 && panel != 0x42))
		return 0;
	for (at = 0; at < 8; at++)
		if (data[at] != O82_HDR_MAGIC[at])
			return 0;
	if (o82_hdr_u32(data + 8) != O82_HDR_VERSION || o82_hdr_u32(data + 12) != panel ||
	    o82_hdr_u32(data + 16) != length || o82_hdr_u32(data + 24) != O82_HDR_NOMINAL_PEAK_NITS ||
	    o82_hdr_u32(data + 28) != O82_HDR_NOMINAL_BLACK_10000)
		return 0;
	for (at = 0; at < 32; at++)
		if (data[32 + at] != hashes[panel == 0x42][at])
			return 0;
	if (o82_hdr_u32(data + 20) != o82_hdr_crc32(data + O82_HDR_HEADER_SIZE, O82_HDR_PAYLOAD_SIZE))
		return 0;
	p = data + O82_HDR_HEADER_SIZE;
	for (curve = 0; curve < 2; curve++) {
		for (channel = 0; channel < 3; channel++) {
			previous = 0;
			for (i = 0; i < O82_HDR_IGC_ENTRIES; i++) {
				value = o82_hdr_u16(p + (i * 3 + channel) * 2);
				if (value > 4095 || value < previous || (!i && value))
					return 0;
				previous = value;
			}
			if (previous != 4095)
				return 0;
		}
		p += O82_HDR_IGC_ENTRIES * 3 * 2;
	}
	for (i = 0; i < O82_HDR_GAMUT_ENTRIES * 3; i++)
		if (o82_hdr_u16(p + i * 2) > 4095)
			return 0;
	p += O82_HDR_GAMUT_ENTRIES * 3 * 2;
	for (channel = 0; channel < 3; channel++) {
		previous = 0;
		for (i = 0; i < O82_HDR_GC_ENTRIES; i++) {
			value = o82_hdr_u16(p + (i * 3 + channel) * 2);
			if (value > 1023 || value < previous)
				return 0;
			previous = value;
		}
	}
	return 1;
}

#endif
