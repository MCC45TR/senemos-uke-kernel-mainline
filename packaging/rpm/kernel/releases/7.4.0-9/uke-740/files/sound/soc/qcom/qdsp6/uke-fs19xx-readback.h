/* SPDX-License-Identifier: GPL-2.0-only */
/* Bounded, in-band diagnostic readback. Expose only runtime observations.
 * Wire reference: AudioReach graphservices558ddfc2 apm_api.h, BSD-3-Clause.
 * RX/TX enable is not proof of the proprietary limiter's physical behavior.
 */
#ifndef UKE_FS19XX_READBACK_H
#define UKE_FS19XX_READBACK_H
#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/string.h>
typedef u8 uke_rb_u8;
typedef u32 uke_rb_u32;
typedef s32 uke_rb_s32;
#else
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <string.h>
typedef uint8_t uke_rb_u8;
typedef uint32_t uke_rb_u32;
typedef int32_t uke_rb_s32;
#endif

#define UKE_RB_GET_CFG 0x01001007
#define UKE_RB_GET_REPLY 0x02001000
#define UKE_RB_BASIC_REPLY 0x02001005
#define UKE_RB_ACCEPTED 0x02001006
#define UKE_RB_REQUEST_BYTES 40
#define UKE_RB_PREDICTION_BYTES 52
#define UKE_RB_PREDICTION_REQUEST_BYTES 88
#define UKE_RB_PREDICTION_PARAMETER 0x10001fc3
#define UKE_RB_COIL_BYTES 96
#define UKE_RB_COIL_REQUEST_BYTES 128
#define UKE_RB_COIL_PARAMETER 0x10001fab
#define UKE_RB_BSG_INFO_BYTES 24
#define UKE_RB_BSG_INFO_REQUEST_BYTES 56
#define UKE_RB_BSG_INFO_PARAMETER 0x10001fb6
#define UKE_RB_R25_PARAMETER 0x10001fa7
#define UKE_RB_R25_BYTES 36
#define UKE_RB_R25_REQUEST_BYTES 72

enum uke_rb_channel {
	UKE_RB_RX_ENABLE,
	UKE_RB_TX_ENABLE,
	UKE_RB_RX_PREDICTION,
	UKE_RB_RX_COIL,
	UKE_RB_RX_BSG_INFO,
	UKE_RB_RX_R25,
};

struct uke_rb_prediction {
	uke_rb_s32 ambient_x10[4], predicted_x10[4];
};

struct uke_rb_coil {
	uke_rb_s32 temperature_q12[4];
	uke_rb_u32 model_match;
};

struct uke_rb_bsg_info {
	uke_rb_s32 voltage_mode, voltage_interval_ms;
	uke_rb_s32 temperature_mode, temperature_interval_ms;
	bool voltage_enabled, temperature_enabled;
};

union uke_rb_temperature {
	uke_rb_u32 r25_match;
	struct uke_rb_prediction prediction;
	struct uke_rb_coil coil;
	struct uke_rb_bsg_info bsg;
};

struct uke_rb_envelope {
	uke_rb_u32 version, header_words, packet_bytes, reserved;
	uke_rb_u32 source_domain, destination_domain, source_port, destination_port;
	uke_rb_u32 token, opcode;
};
struct uke_rb_query {
	uke_rb_u32 port, token, instance, parameter, payload_bytes, remote_status;
	bool pending, enabled;
	int error;
	union uke_rb_temperature temperature;
};

static inline uke_rb_u32 uke_rb_word(const uke_rb_u8 *p)
{
	return (uke_rb_u32)p[0] | (uke_rb_u32)p[1] << 8 |
	       (uke_rb_u32)p[2] << 16 | (uke_rb_u32)p[3] << 24;
}
static inline void uke_rb_put(uke_rb_u8 *p, uke_rb_u32 v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

/* Fitted RX CAPI reports a count, then one-hot channel, ambient and predicted
 * signed tenths fields in four 12-byte records. Only the first byte of each
 * channel field has a contract. A value is an observation, not a safety lease.
 */
static inline int uke_rb_decode_prediction(const uke_rb_u8 *data, size_t bytes,
		struct uke_rb_prediction *out)
{
	struct uke_rb_prediction result;
	unsigned int i;

	if (!data || !out || bytes != UKE_RB_PREDICTION_BYTES || uke_rb_word(data) != 4)
		return -EPROTO;
	for (i = 0; i < 4; i++) {
		const uke_rb_u8 *record = data + 4 + 12 * i;

		if (record[0] != (1U << i))
			return -EPROTO;
		result.ambient_x10[i] = (uke_rb_s32)uke_rb_word(record + 4);
		result.predicted_x10[i] = (uke_rb_s32)uke_rb_word(record + 8);
	}
	*out = result;
	return 0;
}

/* Each fitted RX channel returns a 24-byte model record. The signed Q12
 * temperature follows the resistance estimate. An empty model has no
 * positive resistance. Keep only temperature and require all four records.
 */
static inline int uke_rb_decode_coil(const uke_rb_u8 *data, size_t bytes,
		struct uke_rb_coil *out)
{
	struct uke_rb_coil result = {0};
	unsigned int i;

	if (!data || !out || bytes != UKE_RB_COIL_BYTES)
		return -EPROTO;
	for (i = 0; i < 4; i++) {
		const uke_rb_u8 *record = data + 24 * i;

		if ((uke_rb_s32)uke_rb_word(record) <= 0)
			return -ENODATA;
		result.temperature_q12[i] = (uke_rb_s32)uke_rb_word(record + 4);
	}
	*out = result;
	return 0;
}

/*
 * Fitted RX BSG monitor metadata contains two signed mode/interval pairs
 * with independent enable words. The disabled temperature pair may reuse
 * the voltage scratch. The flags describe monitor demand.
 */
static inline int uke_rb_decode_bsg_info(const uke_rb_u8 *data, size_t bytes,
		struct uke_rb_bsg_info *out)
{
	struct uke_rb_bsg_info result = {};
	uke_rb_u32 voltage, temperature;

	if (!data || !out || bytes != UKE_RB_BSG_INFO_BYTES)
		return -EPROTO;
	voltage = uke_rb_word(data + 4);
	temperature = uke_rb_word(data + 16);
	if (voltage > 1 || temperature > 1)
		return -EPROTO;
	result.voltage_enabled = voltage;
	result.temperature_enabled = temperature;
	if (voltage) {
		result.voltage_mode = (uke_rb_s32)uke_rb_word(data);
		result.voltage_interval_ms = (uke_rb_s32)uke_rb_word(data + 8);
	}
	if (temperature) {
		result.temperature_mode = (uke_rb_s32)uke_rb_word(data + 12);
		result.temperature_interval_ms = (uke_rb_s32)uke_rb_word(data + 20);
	}
	*out = result;
	return 0;
}

static inline size_t uke_rb_request_bytes(unsigned int channel)
{
	switch (channel) {
	case UKE_RB_RX_ENABLE:
	case UKE_RB_TX_ENABLE:
		return UKE_RB_REQUEST_BYTES;
	case UKE_RB_RX_PREDICTION:
		return UKE_RB_PREDICTION_REQUEST_BYTES;
	case UKE_RB_RX_COIL:
		return UKE_RB_COIL_REQUEST_BYTES;
	case UKE_RB_RX_R25:
		return UKE_RB_R25_REQUEST_BYTES;
	case UKE_RB_RX_BSG_INFO:
		return UKE_RB_BSG_INFO_REQUEST_BYTES;
	default:
		return 0;
	}
}

/* There is deliberately no caller-supplied instance, parameter or size. */
static inline int uke_rb_begin(struct uke_rb_query *q, uke_rb_u32 port,
		uke_rb_u32 token, unsigned int channel, uke_rb_u8 *request, size_t bytes)
{
	static const uke_rb_u32 parameters[] = {
		[UKE_RB_RX_ENABLE] = 0x11111611,
		[UKE_RB_TX_ENABLE] = 0x11111601,
		[UKE_RB_RX_PREDICTION] = UKE_RB_PREDICTION_PARAMETER,
		[UKE_RB_RX_COIL] = UKE_RB_COIL_PARAMETER,
		[UKE_RB_RX_BSG_INFO] = UKE_RB_BSG_INFO_PARAMETER,
		[UKE_RB_RX_R25] = UKE_RB_R25_PARAMETER,
	};
	static const uke_rb_u32 lengths[] = {
		[UKE_RB_RX_ENABLE] = 4,
		[UKE_RB_TX_ENABLE] = 4,
		[UKE_RB_RX_PREDICTION] = UKE_RB_PREDICTION_BYTES,
		[UKE_RB_RX_COIL] = UKE_RB_COIL_BYTES,
		[UKE_RB_RX_BSG_INFO] = UKE_RB_BSG_INFO_BYTES,
		[UKE_RB_RX_R25] = UKE_RB_R25_BYTES,
	};

	if (!q || !request || !bytes || bytes != uke_rb_request_bytes(channel) || !port || !token)
		return -EINVAL;
	memset(q, 0, sizeof(*q));
	memset(request, 0, bytes);
	q->port = port;
	q->token = token;
	q->instance = channel == UKE_RB_TX_ENABLE ? 0x49fd : 0x4040;
	q->parameter = parameters[channel];
	q->payload_bytes = lengths[channel];
	q->error = -ENODATA;
	q->pending = true;
	/* apm_cmd_header: no mapped memory; one 8-byte-aligned parameter TLV. */
	uke_rb_put(request + 12, bytes - 16);
	uke_rb_put(request + 16, q->instance);
	uke_rb_put(request + 20, q->parameter);
	uke_rb_put(request + 24, q->payload_bytes);
	return 0;
}

static inline void uke_rb_cancel(struct uke_rb_query *q, int error)
{
	q->pending = false;
	q->enabled = false;
	q->remote_status = 0;
	q->error = error;
	memset(&q->temperature, 0, sizeof(q->temperature));
}

/* Caller serializes begin/reply/cancel and retains the dynamic GPR port.
 * Return1 for a terminal matching reply,0 for an unrelated/interim reply.
 * No contents are logged or copied to a caller-selected buffer.
 */
static inline int uke_rb_reply(struct uke_rb_query *q, const struct uke_rb_envelope *h,
		const uke_rb_u8 *data, size_t bytes)
{
	uke_rb_u32 status;
	size_t payload_bytes;
	int ret = 0;
	if (!q || !h || !q->pending || h->token != q->token ||
	    h->source_domain != 2 || h->destination_domain != 3 ||
	    h->source_port != 1 || h->destination_port != q->port)
		return 0;
	payload_bytes = q->payload_bytes;
	/* Linux names16 bits reserved; fitted GPR uses their low byte as client data. */
	if (!data || h->version || h->header_words != 6 || (h->reserved & 0xff00U) ||
	    bytes > 24 + payload_bytes || h->packet_bytes != 24 + bytes)
		goto malformed;
	if (h->opcode == UKE_RB_ACCEPTED) {
		if (bytes != 4 || uke_rb_word(data) != UKE_RB_GET_CFG)
			goto malformed;
		return 0;
	}
	if (h->opcode == UKE_RB_BASIC_REPLY) {
		if (bytes != 8 || uke_rb_word(data) != UKE_RB_GET_CFG)
			goto malformed;
		status = uke_rb_word(data + 4);
		/* A successful basic ACK carries no enable value. */
		if (!status)
			return 0;
		goto remote_error;
	}
	if (h->opcode != UKE_RB_GET_REPLY || bytes < 4)
		goto malformed;
	status = uke_rb_word(data);
	if (status)
		goto remote_error;
	if ((bytes != 20 + payload_bytes && bytes != 24 + payload_bytes) ||
	    uke_rb_word(data + 4) != q->instance ||
	    uke_rb_word(data + 8) != q->parameter ||
	    uke_rb_word(data + 12) != payload_bytes)
		goto malformed;
	/* Only the TLV payload participates in the result. */
	status = uke_rb_word(data + 16);
	if (status)
		goto remote_error;
	switch (q->parameter) {
	case UKE_RB_PREDICTION_PARAMETER:
		ret = uke_rb_decode_prediction(data + 20, payload_bytes, &q->temperature.prediction);
		break;
	case UKE_RB_COIL_PARAMETER:
		ret = uke_rb_decode_coil(data + 20, payload_bytes, &q->temperature.coil);
		break;
	case UKE_RB_R25_PARAMETER:
		/* The receiving port compares references in place in uke_rb_observe. */
		if (payload_bytes != UKE_RB_R25_BYTES)
			goto malformed;
		break;
	case UKE_RB_BSG_INFO_PARAMETER:
		ret = uke_rb_decode_bsg_info(data + 20, payload_bytes, &q->temperature.bsg);
		break;
	default:
		status = uke_rb_word(data + 20);
		if (status > 1)
			goto malformed;
		q->enabled = status;
		break;
	}
	if (ret) {
		uke_rb_cancel(q, ret);
		return 1;
	}
	q->error = 0;
	q->pending = false;
	return 1;
remote_error:
	uke_rb_cancel(q, -EREMOTEIO);
	q->remote_status = status;
	return 1;
malformed:
	uke_rb_cancel(q, -EPROTO);
	return 1;
}
#ifdef __KERNEL__
struct q6apm;
int q6apm_fs19xx_read_enables(struct q6apm *apm, unsigned int *enabled);
int q6apm_fs19xx_read_prediction(struct q6apm *apm, struct uke_rb_prediction *temperature);
struct uke_fs19xx_state;
int q6apm_fs19xx_read_r25(struct q6apm *apm, unsigned int *match,
			  const struct uke_fs19xx_state *staged);
int q6apm_fs19xx_prepared_r25(struct q6apm *apm, unsigned int *match,
			  const struct uke_fs19xx_state *staged);
int q6apm_fs19xx_read_coil(struct q6apm *apm, struct uke_rb_coil *temperature,
			    const struct uke_fs19xx_state *staged);
int q6apm_fs19xx_read_bsg_info(struct q6apm *apm, struct uke_rb_bsg_info *info);
#endif
#endif
