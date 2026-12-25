/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FS19XX_VI_APM_H
#define UKE_FS19XX_VI_APM_H

#include "uke-fs19xx-vi-read.h"

#define UKE_VI_APM_IID 1
#define UKE_VI_APM_MAP 0x0100100c
#define UKE_VI_APM_MAP_DONE 0x02001001
#define UKE_VI_APM_UNMAP 0x0100100d
#define UKE_VI_APM_CLOSE 0x01001004
#define UKE_VI_APM_BASIC_RSP 0x02001005

static inline int uke_vi_apm_reply(const struct uke_rb_envelope *hdr,
				   const struct uke_vi_read *identity, uke_rb_u32 command,
				   const uke_rb_u8 *payload, size_t bytes, uke_rb_u32 *handle)
{
	if (!command || !uke_vi_matches(hdr, identity, hdr->opcode))
		return -ENOENT;
	if (hdr->opcode == UKE_VI_APM_MAP_DONE && command == UKE_VI_APM_MAP) {
		if (!payload || !uke_vi_envelope_valid(hdr, bytes, 4) || !uke_rb_word(payload))
			return -EPROTO;
		*handle = uke_rb_word(payload);
		return 0;
	}
	if (hdr->opcode != UKE_VI_APM_BASIC_RSP)
		return -ENOENT;
	if (!payload || !uke_vi_envelope_valid(hdr, bytes, 8))
		return -EPROTO;
	if (uke_rb_word(payload) != command)
		return -ENOENT;
	if (uke_rb_word(payload + 4))
		return -EREMOTEIO;
	/* MAP must return its dedicated, nonzero handle before any read. */
	return command == UKE_VI_APM_MAP ? -ENOENT : 0;
}

#endif
