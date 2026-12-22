// SPDX-License-Identifier: GPL-2.0-only
/* COPR-only fixture for the production prepare sequence and candidate callback. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "uke-fs19xx-protocol.h"
#include "uke-fs19xx-readback.h"
typedef uint64_t uke_fs_generation;

typedef uint32_t u32;
typedef uint8_t u8;
struct q6apm_fs19xx {
	struct uke_fs19xx_state data;
	void *owner;
	bool removing, lock, admitted;
	u8 pal_attempted;
	uke_fs_generation model_generation;
	u32 model_match;
	uke_fs_generation probe_generation;
	u32 prepared_match;
	bool probe_armed;
};
struct q6apm { struct q6apm_fs19xx *fs19xx; };
struct q6apm_graph { struct q6apm *apm; void *ar_graph; };
struct apm_module_param_data {
	u32 module_instance_id, param_id, param_size, error_code;
};
struct gpr_pkt { u32 gpr[6], apm[4]; };
#define GPR_HDR_SIZE 24
#define APM_CMD_HDR_SIZE 16
#define APM_CMD_SET_CFG 0x01001006
#define ALIGN(n, a) (((n) + (a) - 1) & ~((size_t)(a) - 1))
#define IS_ERR(p) (!(p))
#define PTR_ERR(p) (-ENOMEM)
#define lockdep_assert_held(p) assert(*(p))
#define memzero_explicit(p, n) memset(p, 0, n)

static struct q6apm_fs19xx fs;
static struct q6apm apm = { &fs };
static struct q6apm_graph graph = { &apm, &graph };
static unsigned int allocated, freed, oob, sent, setters, disables;
static size_t payload;
static bool fail_alloc, fail_send;
static u32 order[6];
static bool muted, reusable;
static u32 synthetic_rx[4];

static struct gpr_pkt *audioreach_alloc_apm_cmd_pkt(size_t bytes, u32 opcode, u32 token)
{
	struct gpr_pkt *pkt;

	assert(allocated == freed && opcode == APM_CMD_SET_CFG && !token);
	if (fail_alloc && bytes == 56)
		return NULL;
	assert(bytes == 24 || bytes == 32 || bytes == 56);
	payload = bytes;
	pkt = calloc(1, sizeof(*pkt) + bytes + 1);
	assert(pkt);
	((u8 *)(pkt + 1))[bytes] = 0xa5;
	allocated++;
	return pkt;
}

static void kfree(struct gpr_pkt *pkt)
{
	u8 *p = (u8 *)(pkt + 1);

	for (size_t i = sizeof(struct apm_module_param_data); i < payload; i++)
		assert(!p[i]);
	assert(p[payload] == 0xa5);
	freed++;
	free(pkt);
}

static int q6apm_fs19xx_oob_send(struct q6apm *a, u32 instance, u32 param,
				const u8 *data, size_t bytes)
{
	assert(muted && a == &apm && instance == UKE_FS19XX_RX_IID && bytes == 5360);
	assert(data == fs.data.tuning && param == 0x10001fb0 && !oob && sent == 1);
	oob++;
	return 0;
}

int q6apm_send_cmd_sync(struct q6apm *, const struct gpr_pkt *, u32);

int uke_fs19xx_pal_check_send(struct q6apm *a, const struct gpr_pkt *pkt, u32 token)
{
	const struct apm_module_param_data *h = (const void *)(pkt + 1);
	const u8 *body = (const u8 *)(h + 1);

	assert(muted && a == &apm && !token && !h->error_code && sent < 6);
	assert(payload == sizeof(*h) + ALIGN(h->param_size, 8));
	order[sent++] = h->param_id;
	if (h->param_id == UKE_FS19XX_RE25_PARAM) {
		assert(fs.pal_attempted == 1 && !setters && h->module_instance_id == UKE_FS19XX_RX_IID);
		setters++;
		assert(h->param_size == 36 && payload == 56);
		assert(uke_fs19xx_word(body) == 4U << 16);
		for (int i = 0; i < 4; i++) {
			assert(!uke_fs19xx_word(body + 4 + i * 8));
			assert(uke_fs19xx_word(body + 8 + i * 8) == 0x2100U + i * 0x101U);
			synthetic_rx[i] = uke_fs19xx_word(body + 8 + i * 8);
		}
		assert(!uke_fs19xx_word(body + 36));
		if (fail_send)
			return -ETIMEDOUT;
	} else if (h->param_size == 10) {
		static const u8 expected_map[] = { 4, 0, 48, 0, 49, 0, 50, 0, 51, 0 };

		assert(h->module_instance_id == 0x4960 && h->param_id == 0x0800108a);
		assert(sent == 1 && !memcmp(body, expected_map, sizeof(expected_map)));
	} else if (h->param_size == 4) {
		if (!uke_fs19xx_word(body))
			disables++;
	} else {
		assert(h->param_size == 8 && h->param_id == 0x10001fc2);
		assert(body[0] == 0x5a);
	}
	return 0;
}

#define guard(kind) check_lock
static void check_lock(const bool *held) { assert(*held); }
static bool q6apm_fs19xx_graph(struct q6apm_graph *g) { return g == &graph; }
static bool q6apm_fs19xx_bsg_reusable(void) { return reusable; }
static void fs19xx_gate(unsigned int mode) { assert(!mode); muted = true; }

#include "callback.inc"

static void reset_fixture(void)
{
	static const u32 labels[] = {2, 1, 8, 4};

	memset(&fs, 0, sizeof(fs));
	memset(synthetic_rx, 0, sizeof(synthetic_rx));
	fs.owner = graph.ar_graph;
	fs.lock = true;
	fs.data.status = UKE_FS_READY;
	fs.data.calibrated = true;
	memcpy(fs.data.positions, labels, sizeof(labels));
	static const u8 classes[] = {1, 11, 36, 34, 7};
	fs.data.tuning[32] = 4;
	for (unsigned int i = 0; i < sizeof(classes); i++)
		fs.data.tuning[48 + 2 * i] = classes[i];
	uke_fs19xx_put_word(fs.data.tuning + 80, 5);
	uke_fs19xx_put_word(fs.data.tuning + 84, 0x10001);
	uke_fs19xx_put_word(fs.data.tuning + 1736, 0x1000b);
	uke_fs19xx_put_word(fs.data.tuning + 5096, 0x10022);
	uke_fs19xx_put_word(fs.data.tuning + 5340, 0x10024);
	memset(fs.data.tuning + 42, 0x29, 4);
	uke_fs19xx_put_word(fs.data.tuning + 2716, 0x10007);
	for (int i = 0; i < 4; i++) {
		u8 *lane = fs.data.tuning + 2744 + 588 * i;

		uke_fs19xx_put_word(lane + 232, 257);
		uke_fs19xx_put_word(lane + 240, 19469);
		uke_fs19xx_put_word(lane + 244, 0x2400U + i);
	}
	for (int i = 0; i < 4; i++)
		uke_fs19xx_put_word(fs.data.re25 + i * 24, 0x2100U + i * 0x101U);
	memset(fs.data.opaque, 0x5a, sizeof(fs.data.opaque));
	fs.data.enable[0][0] = fs.data.enable[1][0] = 1;
	allocated = freed = oob = sent = setters = disables = 0;
	fail_alloc = fail_send = muted = false;
	reusable = true;
}

/* Model just the control's lock and visibility boundary. */
struct snd_soc_component { struct q6apm *dev; };
struct snd_kcontrol { struct snd_soc_component *chip; unsigned long private_value; };
struct snd_ctl_elem_value {
	struct { struct { unsigned int item[2]; } enumerated; struct { long value[9]; } integer; } value;
};
static bool rawio;
static struct { bool faulted; int mode; uke_fs_generation generation; } fs19xx_guard;
#define snd_kcontrol_chip(k) ((k)->chip)
#define dev_get_drvdata(d) (d)
#define capable(cap) rawio
#define capable_noaudit(cap) rawio
#define spin_lock_irqsave(lock, flags) ((flags) = 1)
#define spin_unlock_irqrestore(lock, flags) assert((flags) == 1)
#include "input.inc"
#include "observe.inc"
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define uke_fs_guard_running(g) ((g)->mode == 2 && !(g)->faulted)

static u8 wire[120];
static unsigned int reads;
static bool change_generation;

static int q6apm_fs19xx_read_prediction(struct q6apm *a, struct uke_rb_prediction *out)
{
	assert(a == &apm);
	memset(out, 0, sizeof(*out));
	return 0;
}

static struct uke_rb_envelope begin_coil(struct uke_rb_query *q)
{
	u8 request[UKE_RB_COIL_REQUEST_BYTES];

	assert(!uke_rb_begin(q, 77, 123, UKE_RB_RX_COIL, request, sizeof(request)));
	return (struct uke_rb_envelope) {
		.header_words = 6, .packet_bytes = 140, .source_domain = 2,
		.destination_domain = 3, .source_port = 1, .destination_port = 77,
		.token = 123, .opcode = UKE_RB_GET_REPLY,
	};
}

static int q6apm_fs19xx_read_coil(struct q6apm *a, struct uke_rb_coil *out,
				  const struct uke_fs19xx_state *staged)
{
	struct uke_rb_query q;
	struct uke_rb_envelope h = begin_coil(&q);

	reads++;
	assert(a == &apm && staged == &fs.data);
	assert(uke_rb_observe(&q, &h, wire, 116, staged) && !q.pending);
	*out = q.temperature.coil;
	if (change_generation)
		fs19xx_guard.generation++;
	return q.error;
}

static struct uke_rb_envelope begin_r25(struct uke_rb_query *q)
{
	u8 request[72];

	assert(uke_rb_request_bytes(UKE_RB_RX_R25) == sizeof(request));
	assert(!uke_rb_begin(q, 77, 123, UKE_RB_RX_R25, request, sizeof(request)));
	for (int i = 0; i < 72; i += 4) {
		u32 expected = i == 12 ? 56 : i == 16 ? 0x4040 :
			       i == 20 ? 0x10001fa7 : i == 24 ? 36 : 0;

		assert(uke_rb_word(request + i) == expected);
	}
	return (struct uke_rb_envelope) {
		.header_words = 6, .packet_bytes = 80, .source_domain = 2,
		.destination_domain = 3, .source_port = 1, .destination_port = 77,
		.token = 123, .opcode = UKE_RB_GET_REPLY,
	};
}

static int uke_rb_read(struct q6apm *a, unsigned int first, unsigned int count,
		       unsigned int *enabled, union uke_rb_temperature *out,
		       const struct uke_fs19xx_state *staged)
{
	struct uke_rb_query q;
	struct uke_rb_envelope h = begin_r25(&q);

	assert(a == &apm && staged == &fs.data && first == UKE_RB_RX_R25);
	assert(count == 1 && !enabled && fs.lock);
	reads++;
	assert(uke_rb_observe(&q, &h, wire, 56, staged) && !q.pending);
	*out = q.temperature;
	if (change_generation)
		fs19xx_guard.generation++;
	return q.error;
}

#include "r25.inc"
#include "model.inc"
static void check_r25(unsigned int expected, unsigned int requests)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { .chip = &component };
	struct snd_ctl_elem_value value = {};
	unsigned int before = reads;

	value.value.enumerated.item[0] = 99;
	assert(!fs19xx_r25_get(&ctl, &value));
	assert(value.value.enumerated.item[0] == expected);
	assert(!value.value.enumerated.item[1] && fs.model_match == 0x403);
	assert(reads == before + requests);
}

static void expect_r25(unsigned int expected, unsigned int requests)
{
	check_r25(expected, requests);
	assert(!allocated && !sent && !oob && !fs.pal_attempted);
}

/* Enable words are strict Booleans. A mode flag is not equivalent to 1.
 * Reuse the shipping decoder and never submit a command to a DSP here.
 */
static void exercise_enable_reply(void)
{
	for (unsigned int channel = 0; channel < 2; channel++) {
		for (unsigned int i = 0; i < 128; i++) {
			struct uke_rb_query q;
			struct uke_rb_envelope h = {
				.header_words = 6, .packet_bytes = 48, .source_domain = 2,
				.destination_domain = 3, .source_port = 1, .destination_port = 77,
				.token = 123, .opcode = UKE_RB_GET_REPLY,
			};
			u8 req[40], reply[24] = {};
			u32 flags = (i & 1) | ((i & 2) << 3) | ((i & 60) << 6) | ((i & 64U) << 25);

			assert(!uke_rb_begin(&q, 77, 123, channel, req, sizeof(req)));
			assert(q.instance == (channel ? 0x49fd : 0x4040));
			assert(q.parameter == (channel ? 0x11111601 : 0x11111611));
			assert(q.payload_bytes == 4);
			uke_rb_put(reply + 4, q.instance);
			uke_rb_put(reply + 8, q.parameter);
			uke_rb_put(reply + 12, 4);
			uke_rb_put(reply + 20, flags);
			assert(uke_rb_observe(&q, &h, reply, sizeof(reply), NULL));
			assert(!q.pending && q.error == (i > 1 ? -EPROTO : 0));
			assert(q.enabled == (i == 1));
			assert(!q.temperature.r25_match);
		}
	}
}

static void exercise_probe(void)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { .chip = &component };
	struct snd_ctl_elem_value v = {};
	unsigned int before = reads;

	reset_fixture();
	fs.admitted = true;
	fs.owner = NULL;
	fs19xx_guard.mode = 0;
	rawio = false;
	v.value.integer.value[0] = 1;
	assert(fs19xx_probe_put(&ctl, &v) == -EPERM);
	assert(!fs19xx_separation_get(&ctl, &v) && !v.value.enumerated.item[0]);
	rawio = true;
	assert(!fs19xx_separation_get(&ctl, &v) && v.value.enumerated.item[0] == 1);
	v.value.integer.value[0] = 2;
	assert(fs19xx_probe_put(&ctl, &v) == -EINVAL);
	v.value.integer.value[0] = 1;
	fs19xx_guard.faulted = true;
	assert(fs19xx_probe_put(&ctl, &v) == -EIO);
	fs19xx_guard.faulted = false;
	assert(fs19xx_probe_put(&ctl, &v) == 1);
	assert(fs19xx_probe_put(&ctl, &v) == 0);
	assert(!fs19xx_probe_get(&ctl, &v) && v.value.integer.value[0] == 1);
	fs.owner = graph.ar_graph;
	assert(fs19xx_probe_put(&ctl, &v) == -EBUSY);
	fs.data.status = UKE_FS_PREPARED;
	fs19xx_guard.mode = 1;
	memset(wire, 0, sizeof(wire));
	uke_rb_put(wire + 4, UKE_FS19XX_RX_IID);
	uke_rb_put(wire + 8, UKE_FS19XX_RE25_PARAM);
	uke_rb_put(wire + 12, 36);
	wire[22] = 4;
	for (int i = 0; i < 4; i++)
		uke_rb_put(wire + 28 + 8 * i, uke_rb_word(fs.data.re25 + 24 * i));
	fs19xx_probe_prepared(&graph);
	assert(!fs.probe_armed && fs.prepared_match == 2 && reads == before + 1);
	assert(!fs19xx_prepared_match_get(&ctl, &v) && !v.value.enumerated.item[0]);
	fs.data.status = UKE_FS_RUNNING;
	fs19xx_guard.mode = 2;
	assert(!fs19xx_prepared_match_get(&ctl, &v) && v.value.enumerated.item[0] == 2);
	rawio = false;
	assert(!fs19xx_prepared_match_get(&ctl, &v) && !v.value.enumerated.item[0]);
	rawio = true;
	fs19xx_guard.generation++;
	assert(!fs19xx_prepared_match_get(&ctl, &v) && !v.value.enumerated.item[0]);
	fs.data.status = UKE_FS_PREPARED;
	fs19xx_guard.mode = 1;
	fs19xx_probe_prepared(&graph);
	assert(!fs.prepared_match && reads == before + 1);
	fs.probe_armed = true;
	fs19xx_probe_prepared(&graph);
	assert(!fs.prepared_match && !fs.probe_armed && reads == before + 1);
	fs.probe_generation = fs19xx_guard.generation;
	fs.probe_armed = true;
	change_generation = true;
	fs19xx_probe_prepared(&graph);
	change_generation = false;
	assert(!fs.prepared_match && !fs.probe_armed && reads == before + 2);
	fs.probe_generation = fs19xx_guard.generation;
	fs.probe_armed = true;
	wire[22] = 3;
	fs19xx_probe_prepared(&graph);
	assert(!fs.prepared_match && !fs.probe_armed && reads == before + 3);
	assert(!allocated && !sent && !oob && !fs.pal_attempted);
	fs19xx_guard.mode = 0;
}

static void exercise_r25(void)
{
	struct uke_rb_query q;
	struct uke_rb_envelope h;
	u8 ack[8] = {};

	reset_fixture();
	fs.model_match = 0x403;
	fs.admitted = rawio = true;
	fs.data.status = UKE_FS_RUNNING;
	fs19xx_guard.mode = 2;
	memset(wire, 0, sizeof(wire));
	uke_rb_put(wire + 4, UKE_FS19XX_RX_IID);
	uke_rb_put(wire + 8, UKE_FS19XX_RE25_PARAM);
	uke_rb_put(wire + 12, 36);
	wire[22] = 4;
	for (int i = 0; i < 4; i++)
		uke_rb_put(fs.data.tuning + 2988 + 588 * i, 0x5000U + i);
	for (unsigned int mask = 0; mask < 16; mask++) {
		for (int i = 0; i < 4; i++) {
			u32 staged = uke_rb_word(fs.data.re25 + 24 * i);

			uke_rb_put(wire + 28 + 8 * i, mask & (1U << i) ? staged : 0x5000U + i);
		}
		expect_r25(mask == 0 ? 3 : mask == 15 ? 2 : 1, 1);
	}
	rawio = false;
	expect_r25(0, 0);
	rawio = true;
	fs.admitted = false;
	expect_r25(0, 0);
	fs.admitted = true;
	fs.owner = NULL;
	expect_r25(0, 0);
	fs.owner = graph.ar_graph;
	fs.data.calibrated = false;
	expect_r25(0, 0);
	fs.data.calibrated = true;
	fs.removing = true;
	expect_r25(0, 0);
	fs.removing = false;
	fs.data.status = UKE_FS_PREPARED;
	expect_r25(0, 0);
	fs.data.status = UKE_FS_RUNNING;
	fs19xx_guard.faulted = true;
	expect_r25(0, 0);
	fs19xx_guard.faulted = false;
	change_generation = true;
	expect_r25(0, 1);
	change_generation = false;
	expect_r25(2, 1);
	for (int i = 0; i <= 16; i += 4) {
		wire[i] ^= 1;
		expect_r25(0, 1);
		wire[i] ^= 1;
	}
	wire[22] = 3;
	expect_r25(0, 1);
	wire[22] = 4;
	h = begin_r25(&q);
	h.token++;
	assert(!uke_rb_observe(&q, &h, wire, 56, &fs.data) && q.pending);
	h.token--;
	h.opcode = UKE_RB_BASIC_REPLY;
	h.packet_bytes = 32;
	uke_rb_put(ack, UKE_RB_GET_CFG);
	assert(!uke_rb_observe(&q, &h, ack, 8, &fs.data) && q.pending);
	uke_rb_cancel(&q, -ETIMEDOUT);
	h.opcode = UKE_RB_GET_REPLY;
	h.packet_bytes = 80;
	assert(!uke_rb_observe(&q, &h, wire, 56, &fs.data) && q.error == -ETIMEDOUT);
	assert(!q.temperature.r25_match);
	h = begin_r25(&q);
	assert(uke_rb_observe(&q, &h, wire, 56, NULL) && q.error && !q.temperature.r25_match);
	for (int n = 0; n <= 61; n++) {
		h = begin_r25(&q);
		h.packet_bytes = 24 + n;
		assert(uke_rb_observe(&q, &h, wire, n, &fs.data));
		if (n == 56 || n == 60)
			assert(!q.error && q.temperature.r25_match == 2);
		else
			assert(q.error && !q.temperature.r25_match);
	}
}

static void expect_match(unsigned int expected, unsigned int thermal)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { .chip = &component };
	struct snd_ctl_elem_value value = {};
	unsigned int before = reads;

	assert(!fs19xx_model_get(&ctl, &value));
	assert(value.value.enumerated.item[0] == expected);
	assert(value.value.enumerated.item[1] == thermal);
	assert(reads == before && !allocated && !sent && !oob && !fs.pal_attempted);
}

static void exercise_model(void)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { .chip = &component, .private_value = UKE_RB_RX_COIL };
	struct snd_ctl_elem_value value = {};
	struct uke_rb_query q;
	struct uke_rb_envelope h;

	reset_fixture();
	fs.admitted = rawio = true;
	fs.data.status = UKE_FS_RUNNING;
	fs19xx_guard.mode = 2;
	uke_rb_put(wire + 4, UKE_FS19XX_RX_IID);
	uke_rb_put(wire + 8, UKE_RB_COIL_PARAMETER);
	uke_rb_put(wire + 12, 96);
	expect_match(0, 0);
	for (unsigned int mask = 0; mask < 16; mask++) {
		for (int lane = 0; lane < 4; lane++) {
			u32 staged = uke_rb_word(fs.data.re25 + 24 * lane);
			u32 preset = 0x5000U + lane;
			uke_rb_put(fs.data.tuning + 2988 + 588 * lane, preset);
			uke_rb_put(fs.data.tuning + 2976 + 588 * lane, 257);
			uke_rb_put(wire + 20 + 24 * lane, mask & (1U << lane) ? staged : preset);
			uke_rb_put(wire + 24 + 24 * lane, 102400U + lane);
		}
		assert(!fs19xx_temperature_get(&ctl, &value));
		assert(value.value.integer.value[0] == 1);
		for (int lane = 0; lane < 4; lane++)
			assert(value.value.integer.value[lane + 1] == 102400 + lane);
		expect_match(mask == 0 ? 3 : mask == 15 ? 2 : 1, 1);
	}
	assert(reads == 16);
	for (int i = 0; i < 4; i++)
		uke_rb_put(fs.data.tuning + 2988 + 588 * i, uke_rb_word(fs.data.re25 + 24 * i));
	for (int i = 0; i < 4; i++)
		uke_rb_put(wire + 24 + 24 * i, 102400);
	assert(!fs19xx_temperature_get(&ctl, &value));
	expect_match(4, 4);
	rawio = false;
	expect_match(0, 0);
	rawio = true;
	fs19xx_guard.faulted = true;
	expect_match(0, 0);
	fs19xx_guard.faulted = false;
	fs19xx_guard.generation++;
	expect_match(0, 0);
	change_generation = true;
	assert(!fs19xx_temperature_get(&ctl, &value));
	assert(!value.value.integer.value[0]);
	expect_match(0, 0);
	change_generation = false;
	assert(!fs19xx_temperature_get(&ctl, &value));
	expect_match(4, 4);
	uke_rb_put(wire + 16, 1);
	assert(!fs19xx_temperature_get(&ctl, &value));
	assert(!value.value.integer.value[0]);
	expect_match(0, 0);
	uke_rb_put(wire + 16, 0);

	h = begin_coil(&q);
	h.token++;
	assert(!uke_rb_observe(&q, &h, wire, 116, &fs.data) && q.pending);
	assert(!q.temperature.coil.model_match);
	h.token--;
	h.packet_bytes += 4;
	assert(uke_rb_observe(&q, &h, wire, 120, &fs.data) && !q.error);
	assert(q.temperature.coil.model_match == 0x404);
	for (int n = 0; n < 116; n++) {
		h = begin_coil(&q);
		h.packet_bytes = 24 + n;
		assert(uke_rb_observe(&q, &h, wire, n, &fs.data) && q.error);
		assert(!q.temperature.coil.model_match);
	}
	fs.data.re25[95] = 1;
	assert(!fs19xx_temperature_get(&ctl, &value));
	assert(value.value.integer.value[0] == 1);
	expect_match(0, 0);
	fs.data.re25[95] = 0;
	assert(!fs19xx_temperature_get(&ctl, &value));
	expect_match(4, 4);
	fs.data.status = UKE_FS_READY;
	expect_match(0, 0);
	fs.data.status = UKE_FS_RUNNING;
	fs.removing = true;
	expect_match(0, 0);
	fs.removing = false;
	fs.owner = NULL;
	expect_match(0, 0);
}

static void expect_format(unsigned int expected)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { .chip = &component };
	struct snd_ctl_elem_value value;

	memset(&value, 0xa5, sizeof(value));
	assert(!fs19xx_pal_get(&ctl, &value));
	assert(value.value.enumerated.item[0] == expected);
	assert(!allocated && !sent && !oob && !fs.pal_attempted);
}

static void exercise_input(void)
{
	reset_fixture();
	fs.admitted = true;
	rawio = false;
	expect_format(0);
	rawio = true;
	expect_format(2);
	fs.data.status = UKE_FS_PREPARED;
	expect_format(2);
	fs.data.status = UKE_FS_RUNNING;
	expect_format(2);
	fs19xx_guard.faulted = true;
	expect_format(0);
	fs19xx_guard.faulted = false;
	fs.removing = true;
	expect_format(0);
	fs.removing = false;
	fs.admitted = false;
	expect_format(0);
	fs.admitted = true;
	fs.data.status = UKE_FS_STAGING;
	expect_format(0);
	fs.data.status = UKE_FS_FAULT;
	expect_format(0);
	fs.data.status = UKE_FS_READY;
	fs.data.calibrated = false;
	expect_format(0);
	fs.data.calibrated = true;
	fs.data.positions[3] = 1;
	expect_format(1);
}

static int submit(void)
{
	return q6apm_fs19xx_prepare(&graph);
}

/* Exercise the packet and mixer paths together. A successful transport
 * can still leave an old reference in any lane. A later profile change
 * can replace any subset without changing the host graph generation.
 */
static void exercise_retention(void)
{
	for (unsigned int pair = 0; pair < 4096; pair++) {
		unsigned int retained = pair & 15;
		unsigned int identical = pair >> 8;

		reset_fixture();
		for (int i = 0; i < 4; i++) {
			u32 host = uke_rb_word(fs.data.re25 + 24 * i);

			uke_rb_put(fs.data.tuning + 2988 + 588 * i,
				   (identical & (1U << i)) ? host : 0x5000U + i);
		}
		assert(!submit() && fs.data.status == UKE_FS_PREPARED);
		fs.model_match = 0x403;
		fs.admitted = rawio = true;
		fs19xx_guard.mode = 2;
		check_r25(0, 0);
		fs.data.status = UKE_FS_RUNNING;
		memset(wire, 0, sizeof(wire));
		uke_rb_put(wire + 4, UKE_FS19XX_RX_IID);
		uke_rb_put(wire + 8, UKE_FS19XX_RE25_PARAM);
		uke_rb_put(wire + 12, 36);
		wire[22] = 4;
		for (int pass = 0; pass < 2; pass++) {
			bool staged, preset;

			if (pass)
				retained &= ~((pair >> 4) & 15);
			for (int i = 0; i < 4; i++) {
				u32 seed = uke_rb_word(fs.data.tuning + 2988 + 588 * i);

				assert(synthetic_rx[i] == uke_rb_word(fs.data.re25 + 24 * i));
				uke_rb_put(wire + 28 + 8 * i,
					   (retained & (1U << i)) ? synthetic_rx[i] : seed);
			}
			/* Equal words cannot attest a write to that lane. */
			staged = (retained | identical) == 15;
			preset = !(retained & ~identical);
			check_r25(1 + staged + 2 * preset, 1);
		}
		change_generation = true;
		check_r25(0, 1);
		change_generation = false;
		fs.data.status = UKE_FS_READY;
		assert(submit() == -EALREADY && fs.data.status == UKE_FS_FAULT);
		assert(fs.pal_attempted == 1 && setters == 1 && sent == 6 && oob == 1);
		assert(allocated == 6 && freed == 6);
	}
}

void exercise_prepare(void)
{
	const u32 rx = UKE_FS19XX_RX_IID, id = UKE_FS19XX_RE25_PARAM;
	const u8 *data = fs.data.re25;
	const size_t len = sizeof(fs.data.re25);
	exercise_input();
	exercise_model();
	exercise_enable_reply();
	exercise_r25();
	exercise_retention();
	exercise_probe();

	reset_fixture();
	reusable = false;
	assert(submit() == -EBUSY && !sent && !oob && !allocated);
	reusable = true;
	assert(!submit());
	assert(fs.data.status == UKE_FS_PREPARED && oob == 1 && setters == 1);
	assert(!disables && sent == 6 && allocated == 6 && freed == 6);
	assert(order[3] == id && order[4] == 0x11111601 && order[5] == 0x11111611);
	assert(submit() == -EALREADY && setters == 1 && sent == 6 && oob == 1);
	assert(fs.data.status == UKE_FS_FAULT && fs.pal_attempted == 1);

	for (int mode = 0; mode < 7; mode++) {
		reset_fixture();
		fail_alloc = mode == 0;
		fail_send = mode == 1;
		if (mode == 2)
			fs.data.positions[2] = 2;
		if (mode == 3)
			fs.data.re25[95] = 1;
		if (mode == 4)
			fs.data.tuning[45] ^= 1;
		if (mode == 5)
			fs.data.tuning[2718] = 0;
		if (mode == 6)
			fs.data.tuning[2744 + 3 * 588 + 240] ^= 1;
		assert(submit() == (fail_alloc ? -ENOMEM : fail_send ? -ETIMEDOUT : -EINVAL));
		assert(fs.data.status == UKE_FS_FAULT && !fs.data.calibrated);
		assert(oob == 1 && allocated == freed && setters == fail_send && disables == 2);
		assert(order[sent - 2] == 0x11111611 && order[sent - 1] == 0x11111601);
		assert(fs.pal_attempted == fail_send);
		if (fail_send) {
			fs.data.status = UKE_FS_READY;
			fs.data.calibrated = true;
			assert(submit() == -EALREADY && sent == 6 && setters == 1 && oob == 1);
		}
		for (size_t i = 0; i < len; i++)
			assert(!data[i]);
	}

	reset_fixture();
	for (size_t n = 0; n <= 5361; n++)
		if (n != len)
			assert(fs19xx_send(&graph, rx, id, data, n) == -EINVAL);
	assert(fs19xx_send(&graph, UKE_FS19XX_TX_IID, id, data, len) == -EINVAL);
	assert(fs19xx_send(&graph, rx, id, fs.data.tuning, len) == -ENODATA);
	fs.removing = true;
	assert(fs19xx_send(&graph, rx, id, data, len) == -ENODATA);
	fs.removing = false;
	fs.owner = &fs;
	assert(fs19xx_send(&graph, rx, id, data, len) == -ENODATA);
	fs.owner = graph.ar_graph;
	fs.data.calibrated = false;
	assert(fs19xx_send(&graph, rx, id, data, len) == -ENODATA);
	fs.data.calibrated = true;
	fs.data.status = UKE_FS_PREPARED;
	assert(fs19xx_send(&graph, rx, id, data, len) == -ENODATA);
	assert(!sent && !allocated && !oob);
}
