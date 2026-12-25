/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FS19XX_VI_READ_H
#define UKE_FS19XX_VI_READ_H

#include "uke-fs19xx-readback.h"

#define UKE_VI_FORMAT_EVENT 0x06001000
#define UKE_VI_READ_DONE 0x05001005
#define UKE_VI_FORMAT_BYTES 32
#define UKE_VI_DONE_BYTES 56
#define UKE_VI_FRAME_BYTES 16
#define UKE_VI_MAX_READ_BYTES 4096
/* Keep the 4 KiB mapping. Request five 1 ms blocks at 48 kHz. */
#define UKE_VI_PROBE_BLOCKS 5
#define UKE_VI_PROBE_BYTES (UKE_VI_PROBE_BLOCKS * 48 * UKE_VI_FRAME_BYTES)
#define UKE_VI_PCM_ID 0x09001000
#define UKE_VI_PCM_EXTN_ID 0x09001011

enum uke_vi_pcm_layout {
	UKE_VI_PCM_NONE,
	UKE_VI_PCM_INTERLEAVED,
	UKE_VI_PCM_DEINTERLEAVED_PACKED,
};

struct uke_vi_read {
	uke_rb_u32 endpoint, port, token;
	uke_rb_u32 address_low, address_high, map_handle, capacity;
};

static inline bool uke_vi_matches(const struct uke_rb_envelope *h,
				  const struct uke_vi_read *request, uke_rb_u32 opcode)
{
	return h->source_domain == 2 && h->destination_domain == 3 &&
	       h->source_port == request->endpoint && h->destination_port == request->port &&
	       h->token == request->token && h->opcode == opcode;
}

static inline bool uke_vi_envelope_valid(const struct uke_rb_envelope *h,
					 size_t bytes, size_t expected)
{
	return bytes == expected && !h->version && h->header_words == 6 &&
	       !(h->reserved & 0xff00U) && h->packet_bytes == 24 + expected;
}

/* A format event uses the event registration token. A read completion uses
 * the individual buffer request token. The caller owns both lifetimes.
 */
static inline int uke_vi_check_format(const struct uke_rb_envelope *h,
				      const struct uke_vi_read *registration,
				      const uke_rb_u8 *data, size_t bytes,
				      enum uke_vi_pcm_layout *layout)
{
	static const uke_rb_u8 channels[] = { 48, 49, 50, 51 };
	uke_rb_u32 id, width, payload_bytes;

	if (!uke_vi_matches(h, registration, UKE_VI_FORMAT_EVENT))
		return -ENOENT;
	if (!data || !uke_vi_envelope_valid(h, bytes, UKE_VI_FORMAT_BYTES))
		return -EPROTO;
	/* The sender counts only the 16 fixed PCM bytes in the size field.
	 * Classic PCM also allows the documented count including the map.
	 */
	payload_bytes = uke_rb_word(data + 8);
	if (payload_bytes != 16 && payload_bytes != 20)
		return -EPROTO;
	/* Fixed-point PCM, LE, four 32-bit Q31 channels. */
	if (uke_rb_word(data) != 1 || uke_rb_word(data + 12) != 48000 ||
	    uke_rb_word(data + 20) != (32U | 31U << 16) ||
	    uke_rb_word(data + 24) != (1U | 4U << 16) ||
	    memcmp(data + 28, channels, sizeof(channels)))
		return -EPROTO;

	id = uke_rb_word(data + 4);
	width = uke_rb_word(data + 16);
	/* The fitted reader reports PCM_EXTN, packed planes, and size 16. */
	if (id == UKE_VI_PCM_ID && width == (32U | 1U << 16 | 1U << 24))
		*layout = UKE_VI_PCM_INTERLEAVED;
	else if (id == UKE_VI_PCM_EXTN_ID && payload_bytes == 16 &&
		 width == (32U | 1U << 16 | 2U << 24))
		*layout = UKE_VI_PCM_DEINTERLEAVED_PACKED;
	else
		return -EPROTO;
	return 0;
}

/* The fitted ADSP emits a 56-byte completion, with timestamp at byte 20.
 * Require the no-metadata mode and return the number of complete PCM frames.
 * This does not access DMA memory or interpret the amplifier feedback words.
 */
static inline int uke_vi_read_frames(const struct uke_rb_envelope *h,
				     const struct uke_vi_read *request, bool format_valid,
				     const uke_rb_u8 *data, size_t bytes)
{
	uke_rb_u32 pcm_bytes, dsp_frames;

	if (!uke_vi_matches(h, request, UKE_VI_READ_DONE))
		return -ENOENT;
	if (!data || !uke_vi_envelope_valid(h, bytes, UKE_VI_DONE_BYTES))
		return -EPROTO;
	if (!request->map_handle || !request->capacity ||
	    request->capacity > UKE_VI_MAX_READ_BYTES || request->capacity % UKE_VI_FRAME_BYTES ||
	    request->address_low % 64 || uke_rb_word(data + 4) != request->address_low ||
	    uke_rb_word(data + 8) != request->address_high ||
	    uke_rb_word(data + 12) != request->map_handle)
		return -EPROTO;
	if (uke_rb_word(data) || uke_rb_word(data + 36))
		return -EIO;
	if ((uke_rb_word(data + 28) & 0x7fffffffU) ||
	    uke_rb_word(data + 40) || uke_rb_word(data + 44) ||
	    uke_rb_word(data + 48) || uke_rb_word(data + 52))
		return -EPROTO;
	pcm_bytes = uke_rb_word(data + 16);
	dsp_frames = uke_rb_word(data + 32);
	if (pcm_bytes > request->capacity || pcm_bytes % UKE_VI_FRAME_BYTES ||
	    dsp_frames > pcm_bytes / UKE_VI_FRAME_BYTES || (!dsp_frames && pcm_bytes))
		return -EPROTO;
	if (!format_valid || !pcm_bytes)
		return -ENODATA;
	/* Short planar transfers cannot distinguish packed and padded strides. */
	if (request->capacity == UKE_VI_PROBE_BYTES &&
	    (pcm_bytes != request->capacity || dsp_frames != UKE_VI_PROBE_BLOCKS))
		return -EPROTO;
	return pcm_bytes / UKE_VI_FRAME_BYTES;
}

#endif
