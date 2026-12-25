/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FS19XX_BSG_H
#define UKE_FS19XX_BSG_H

#include "uke-fs19xx-readback.h"

#define UKE_BSG_SET_CFG 0x01001006
#define UKE_BSG_APM_PORT 1
#define UKE_BSG_TOKEN_BASE 0x80000000U
#define UKE_BSG_PARAM 0x10001fb5
#define UKE_BSG_REQUEST_BYTES 48
#define UKE_BSG_INTERVAL_MS 2000

static inline bool uke_bsg_wants_voltage(const struct uke_rb_bsg_info *info)
{
	return info->voltage_enabled && info->voltage_mode == 1 &&
	       info->voltage_interval_ms == UKE_BSG_INTERVAL_MS &&
	       !info->temperature_enabled;
}

static inline bool uke_bsg_voltage_changed(int previous, int sample)
{
	/* Compare positive int values, so neither subtraction can overflow. */
	if (sample <= 0)
		return false;
	return !previous || sample - previous >= 10000 || previous - sample >= 10000;
}

static inline void uke_bsg_encode(uke_rb_u8 *payload, int voltage_uv)
{
	memset(payload, 0, UKE_BSG_REQUEST_BYTES);
	uke_rb_put(payload + 12, 32);
	uke_rb_put(payload + 16, 0x4040);
	uke_rb_put(payload + 20, UKE_BSG_PARAM);
	uke_rb_put(payload + 24, 16);
	uke_rb_put(payload + 32, 1);
	uke_rb_put(payload + 36, voltage_uv);
}

/* A terminal status of either sign retires this exact command. */
static inline bool uke_bsg_terminal(const struct uke_rb_envelope *reply,
				   unsigned int port, unsigned int token,
				   const uke_rb_u8 *payload, size_t bytes)
{
	return !reply->version && reply->header_words == 6 &&
	       reply->packet_bytes == 32 && !(reply->reserved & 0xff00U) &&
	       reply->source_domain == 2 && reply->destination_domain == 3 &&
	       reply->source_port == UKE_BSG_APM_PORT && reply->destination_port == port &&
	       reply->token == token && reply->opcode == UKE_RB_BASIC_REPLY &&
	       payload && bytes == 8 && uke_rb_word(payload) == UKE_BSG_SET_CFG;
}

#endif
