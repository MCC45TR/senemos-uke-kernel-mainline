// SPDX-License-Identifier: GPL-2.0-only
/* COPR-only fixture for the production prepare sequence and candidate callback. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "uke-fs19xx-protocol.h"

typedef uint32_t u32;
typedef uint8_t u8;
struct q6apm_fs19xx {
	struct uke_fs19xx_state data;
	void *owner;
	bool removing, lock, admitted;
	u8 pal_attempted;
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
	fs.owner = graph.ar_graph;
	fs.lock = true;
	fs.data.status = UKE_FS_READY;
	fs.data.calibrated = true;
	memcpy(fs.data.positions, labels, sizeof(labels));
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
struct snd_kcontrol { struct snd_soc_component *chip; };
struct snd_ctl_elem_value {
	struct { struct { unsigned int item[1]; } enumerated; } value;
};
static bool rawio;
static struct { bool faulted; } fs19xx_guard;
#define snd_kcontrol_chip(k) ((k)->chip)
#define dev_get_drvdata(d) (d)
#define capable(cap) rawio
#define spin_lock_irqsave(lock, flags) ((flags) = 1)
#define spin_unlock_irqrestore(lock, flags) assert((flags) == 1)
#include "input.inc"

static void expect_format(unsigned int expected)
{
	struct snd_soc_component component = { &apm };
	struct snd_kcontrol ctl = { &component };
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

void exercise_prepare(void)
{
	const u32 rx = UKE_FS19XX_RX_IID, id = UKE_FS19XX_RE25_PARAM;
	const u8 *data = fs.data.re25;
	const size_t len = sizeof(fs.data.re25);
	exercise_input();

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

	for (int mode = 0; mode < 4; mode++) {
		reset_fixture();
		fail_alloc = mode == 0;
		fail_send = mode == 1;
		if (mode == 2)
			fs.data.positions[2] = 2;
		if (mode == 3)
			fs.data.re25[95] = 1;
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
