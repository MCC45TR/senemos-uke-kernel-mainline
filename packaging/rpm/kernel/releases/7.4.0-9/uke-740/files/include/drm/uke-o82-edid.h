/* SPDX-License-Identifier: MIT */
#ifndef _DRM_UKE_O82_EDID_H
#define _DRM_UKE_O82_EDID_H

#define O82_HDR_EDID_SIZE 384
#define O82_COLOR_SRGB 0
#define O82_COLOR_P3 1

/* EDID describes the selected transform; its LUTs remain private driver data. */
static inline int o82_color_make_edid(unsigned char edid[O82_HDR_EDID_SIZE],
		unsigned int primaries, unsigned int native_hdr)
{
	static const unsigned char signature[8] = {0, 255, 255, 255, 255, 255, 255, 0};
	static const char name[] = "O82 Panel\n   ";
	/* Logical sRGB / Display-P3 inputs, both D65; never factory LUT contents. */
	static const unsigned short gamuts[2][8] = {
		{655, 338, 307, 614, 154, 61, 320, 337},
		{696, 328, 271, 707, 154, 61, 320, 337},
	};
	unsigned char *cta, *did, *timing;
	unsigned int i, sum, clock = 96743 - 1;
	/* Existing OEM 120 Hz: 3200/3490 by 2136/2310, 967428 kHz. */
	static const unsigned short dimensions[8] = {3199, 289, 225, 31, 2135, 173, 25, 1};

	if (!edid || primaries > O82_COLOR_P3 || native_hdr > 1)
		return 0;
	cta = edid + 128;
	did = edid + 256;
	timing = did + 8;
	for (i = 0; i < O82_HDR_EDID_SIZE; i++)
		edid[i] = 0;
	for (i = 0; i < 8; i++)
		edid[i] = signature[i];
	edid[8] = 0x31; edid[9] = 0xd8; /* LNX, not a fabricated OEM/unit identity. */
	edid[10] = 0x82;
	edid[17] = 36;
	/* EDID 1.2 permits no base DTD; every native clock exceeds its limit. */
	edid[18] = 1; edid[19] = 2;
	edid[20] = 0x80; /* Digital RGB; the connector separately fixes 10 bpc. */
	edid[21] = 24; edid[22] = 16; edid[23] = 120;
	for (i = 0; i < 8; i++) {
		edid[27 + i] = gamuts[primaries][i] >> 2;
		edid[25 + i / 4] |= (gamuts[primaries][i] & 3) << (6 - (i % 4) * 2);
		edid[38 + i * 2] = 1; edid[39 + i * 2] = 1;
	}
	edid[57] = 0xfc;
	for (i = 0; i < 13; i++)
		edid[59 + i] = name[i];
	edid[75] = edid[93] = edid[111] = 0x10;
	edid[126] = 2;
	cta[0] = 2; cta[1] = 3; cta[2] = native_hdr ? 15 : 4;
	if (native_hdr) {
		cta[4] = 0xe3; cta[5] = 5; cta[6] = 0x80; /* BT.2020 RGB. */
		cta[8] = 0xe6; cta[9] = 6; cta[10] = 5; cta[11] = 1;
		/* Nominal OEM peak and black. No frame-average limit is known. */
		cta[12] = 98; cta[14] = 71;
	}
	/* Include one zero padding header inside the DisplayID checksum domain. */
	did[0] = 0x70; did[1] = 0x13; did[2] = 26;
	did[5] = 3; did[6] = 1; did[7] = 20;
	timing[0] = clock; timing[1] = clock >> 8; timing[2] = clock >> 16;
	timing[3] = 0x80;
	for (i = 0; i < 8; i++) {
		timing[4 + i * 2] = dimensions[i];
		timing[5 + i * 2] = dimensions[i] >> 8;
	}
	/* DisplayID's inner checksum excludes the outer EDID extension tag. */
	for (sum = 0, i = 1; i < 31; i++)
		sum += did[i];
	did[31] = (unsigned char)-sum;
	for (unsigned int block = 0; block < 3; block++) {
		for (sum = 0, i = 0; i < 127; i++)
			sum += edid[block * 128 + i];
		edid[block * 128 + 127] = (unsigned char)-sum;
	}
	return 1;
}

#endif
