// SPDX-License-Identifier: GPL-2.0-only
/* Host fixtures. Tokens and injected errors have no hardware meaning. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIT(i) (1U << (i))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define swap(a, b) do { __auto_type tmp = (a); (a) = (b); (b) = tmp; } while (0)
#define dev_err(...) ((void)0)
#define dev_warn(...) ((void)0)

struct device_node {
	const char *name;
	struct device_node *child;
};
struct device {
	struct device_node *of_node;
	int state, refs;
};
static bool fitted, soc;
static bool of_machine_is_compatible(const char *id)
{
	if (!strcmp(id, "xiaomi,uke"))
		return fitted;
	assert(!strcmp(id, "qcom,sm7675"));
	return soc;
}
#define for_each_available_child_of_node_scoped(np, it) \
	for (struct device_node *it = (np)->child; it; it = NULL)
#define of_device_is_compatible(node, id) (!strcmp((node)->name, (id)))

enum { QCOM_PAS_STOP_IDLE, STOPPING, STOP_ERROR, QCOM_PAS_STOP_DONE };
struct rail { bool load, voltage, enabled; };
struct qcom_pas {
	struct device **proxy_pds;
	int proxy_pd_count, stop_phase, proxy_error;
	unsigned *proxy_pd_performance_states;
	unsigned proxy_enable_mask, proxy_voltage_mask, proxy_load_mask;
	unsigned proxy_regulator_count, proxy_regulator_level, proxy_regulator_load;
	struct { struct rail *consumer; } proxy_regs[3];
};

static unsigned call, fail_at;
static int operation(void)
{
	return (++call == fail_at) ? -EIO : 0;
}
static int set_flag(bool *value, bool next)
{
	if (operation())
		return -EIO;
	*value = next;
	return 0;
}
static int regulator_set_load(struct rail *r, int load)
{
	return set_flag(&r->load, load);
}
static int regulator_set_voltage(struct rail *r, int level, int max)
{
	assert(max == INT_MAX && (level || !r->enabled));
	return set_flag(&r->voltage, level);
}
static int regulator_enable(struct rail *r)
{
	assert(!r->enabled && r->voltage);
	return set_flag(&r->enabled, true);
}
static int regulator_disable(struct rail *r)
{
	assert(r->enabled);
	return set_flag(&r->enabled, false);
}
static void dev_pm_genpd_set_performance_state(struct device *d, int state)
{
	d->state = state;
}
static int pm_runtime_get_sync(struct device *d)
{
	assert(d->state && !d->refs);
	d->refs++;
	return operation();
}
static void pm_runtime_put(struct device *d)
{
	assert(d->refs == 1);
	d->refs--;
}
#define pm_runtime_put_noidle pm_runtime_put

enum { SWRM_VERSION_2_0_0 = 1, MASTER_ID_TX = 2, SWRM_COMP_SW_RESET = 3 };
struct qcom_swrm_ctrl {
	int version, irq, enumeration;
	struct { int controller_id; } bus;
	int (*reg_write)(struct qcom_swrm_ctrl *, int, int);
};
static int init_first, init_next, reset_error, irq_depth, writes;
static int qcom_swrm_init(struct qcom_swrm_ctrl *ctrl)
{
	if (!call++)
		return init_first;
	assert(call == 2 && irq_depth == 1 && ctrl->enumeration == 0);
	return init_next;
}
static void disable_irq(int irq) { assert(irq == 1 && !irq_depth); irq_depth++; }
static void enable_irq(int irq) { assert(irq == 1 && irq_depth == 1); irq_depth--; }
static void reinit_completion(int *done) { *done = 0; }
static void usleep_range(int a, int b) { assert(a <= b && irq_depth); }
static int reset(struct qcom_swrm_ctrl *ctrl, int reg, int val)
{
	assert(ctrl->irq && irq_depth && reg == SWRM_COMP_SW_RESET && val == 1);
	writes++;
	return reset_error;
}

#define UCSI_UKE_MIPPS BIT(3)
struct ucsi {
	struct device *dev;
	struct { bool (*contract_online)(struct ucsi *); } *ops;
	unsigned int quirks, uke_init_retries;
	bool connector, ready;
};
static bool online(struct ucsi *u) { return u->ready; }

struct clock_ref { const char *id; };
struct cci {
	int nclocks, nbus_clocks;
	struct clock_ref clocks[9];
};
static struct clock_ref *order[2];
static int sizes[2], depth;
static int clk_bulk_prepare_enable(int size, struct clock_ref *clocks)
{
	assert(depth < 2 && size > 0);
	if (operation())
		return -EIO;
	order[depth] = clocks;
	sizes[depth++] = size;
	return 0;
}
static void clk_bulk_disable_unprepare(int size, struct clock_ref *clocks)
{
	assert(depth > 0);
	depth--;
	assert(clocks == order[depth] && size == sizes[depth]);
}

typedef uint8_t u8;
#define MAX_ELD_BYTES 128
#define DRM_ELD_HEADER_BLOCK_SIZE 4
/* Model the helper outputs separately from the SADs being tested. */
#define drm_eld_sad(eld) ((eld)[0] ? (eld) + 4 : NULL)
#define drm_eld_sad_count(eld) ((eld)[1])
#define drm_eld_size(eld) ((eld)[2])
#define drm_eld_calc_baseline_block_size(eld) ((eld)[3])

#include "driver.inc"

static void test_pas(void)
{
	struct rail r[3] = {0};
	struct qcom_pas p = { .proxy_regulator_count = 3,
		.proxy_regulator_level = 1, .proxy_regulator_load = 1 };
	struct device pd[3] = {0}, *pds[] = {pd, pd + 1, pd + 2};
	unsigned states[] = { 1, 2, 3 };

	for (int i = 0; i < 3; i++)
		p.proxy_regs[i].consumer = r + i;
	for (int i = 0; i < 4; i++) {
		p.stop_phase = i;
		assert(qcom_pas_boot_allowed(&p) == (i == 0 || i == 3));
	}
	for (unsigned n = 0; n <= 9; n++) {
		for (unsigned m = 0; m <= 9; m++) {
			call = 0;
			fail_at = n;
			assert(qcom_pas_proxy_enable(&p) == (n ? -EIO : 0));
			if (n) {
				assert(!(p.proxy_enable_mask | p.proxy_voltage_mask | p.proxy_load_mask));
				assert(!qcom_pas_proxy_enable(&p));
			}
			assert(!qcom_pas_proxy_enable(&p));
			assert(p.proxy_enable_mask == 7 && p.proxy_voltage_mask == 7 &&
			       p.proxy_load_mask == 7);
			call = 0;
			fail_at = m;
			assert(qcom_pas_proxy_disable(&p) == (m ? -EIO : 0));
			assert(p.proxy_error == (m ? -EIO : 0));
			assert(!qcom_pas_proxy_disable(&p));
			assert(!(p.proxy_enable_mask | p.proxy_voltage_mask | p.proxy_load_mask));
			for (int i = 0; i < 3; i++)
				assert(!r[i].enabled && !r[i].voltage && !r[i].load);
		}
	}
	p = (struct qcom_pas){ .proxy_pds = pds, .proxy_pd_count = 3 };
	for (int explicit = 0; explicit < 2; explicit++) {
		p.proxy_pd_performance_states = explicit ? states : NULL;
		for (fail_at = 0; fail_at <= 3; fail_at++) {
			call = 0;
			assert(qcom_pas_proxy_enable(&p) == (fail_at ? -EIO : 0));
			if (!fail_at)
				assert(!qcom_pas_proxy_disable(&p));
			for (int i = 0; i < 3; i++)
				assert(!pd[i].state && !pd[i].refs);
		}
	}
	puts("PAS stop gates, 100 rail cycles and 8 domain cycles passed");
}

static void test_links(void)
{
	for (unsigned i = 0; i < 64; i++) {
		fitted = i & 1;
		struct qcom_swrm_ctrl ctrl = {
			.version = (i & 2) ? SWRM_VERSION_2_0_0 : 0,
			.bus.controller_id = (i & 4) ? MASTER_ID_TX : 0,
			.reg_write = reset, .enumeration = 1, .irq = 1,
		};
		call = writes = 0;
		init_first = (i & 8) ? -ETIMEDOUT : 0;
		reset_error = (i & 16) ? -EIO : 0;
		init_next = (i & 32) ? -ETIMEDOUT : 0;
		bool retry = (i & 15) == 15;
		int expected = retry ? (reset_error ? reset_error : init_next) : 0;
		assert(qcom_swrm_init_at_probe(&ctrl) == expected);
		assert(!irq_depth && writes == retry);
		assert(call == 1U + (retry && !reset_error));
	}
	for (unsigned i = 0; i < 64; i++) {
		struct device_node node = { .name = (i & 2) ? "xiaomi,uke-typec-pmic-glink" : "" };
		struct device dev = { .of_node = &node };
		struct ucsi u = { .dev = &dev, .quirks = (i & 4) ? UCSI_UKE_MIPPS : 0,
			.connector = i & 8, .ready = i & 16 };
		typeof(*u.ops) ops = { .contract_online = online };
		u.ops = &ops;
		fitted = i & 1;
		assert(ucsi_uke_freeze_connector(&u) == ((i & 3) == 3));
		for (unsigned j = 0; j < 5; j++) {
			bool allowed = (i & 60) == 52 && j < 3;
			assert(ucsi_uke_retry_init(&u, (i & 32) ? -ETIMEDOUT : -EIO) == allowed);
		}
		assert(u.uke_init_retries == ((i & 60) == 52 ? 3U : 0U));
	}
	for (unsigned i = 0; i < 64; i++) {
		struct device_node child = { .name = (i & 4) ? "xiaomi,uke-wcn6750-bt" : "" };
		struct device_node np = { .child = (i & 8) ? &child : NULL };
		fitted = i & 1;
		soc = i & 2;
		assert(qcom_geni_serial_uke_bt(&np, !!(i & 16), i & 32) == (i == 31));
	}
	puts("SoundWire, UCSI and GENI Bluetooth 64 cases each passed");
}

static void test_cci(void)
{
	struct cci c = { .nclocks = 9, .clocks = {
		{ "soc_ahb" }, { "soc_axi_hf" }, { "soc_axi_sf" },
		{ "cpas_ahb" }, { "cpas_core_ahb" }, { "cpas_fast_ahb" },
		{ "camnoc_axi" }, { "cci_src" }, { "cci" },
	} };

	for (int j = 0; j < 9; j++) {
		struct cci bad = c;
		bad.clocks[j].id = NULL;
		assert(cci_sm7675_clock_boundary(&bad) == (j == 3 ? -ENOENT : -EINVAL));
	}
	for (int legacy = 0; legacy < 2; legacy++) {
		if (legacy)
			c = (struct cci){ .nclocks = 4,
				.clocks = {{ "camnoc_axi" }, { "cpas_ahb" }, { "cci_src" }, { "cci" }} };
		c.nbus_clocks = cci_sm7675_clock_boundary(&c);
		assert(c.nbus_clocks == (legacy ? 1 : 6));
		assert(!strcmp(c.clocks[c.nbus_clocks].id, "camnoc_axi"));
		for (fail_at = 0; fail_at <= 2; fail_at++) {
			call = 0;
			assert(cci_enable_clocks(&c) == (fail_at ? -EIO : 0));
			if (!fail_at) {
				assert(depth == 2 && order[0] == c.clocks &&
				       order[1] == c.clocks + c.nbus_clocks);
				cci_disable_clocks(&c);
			}
			assert(!depth);
		}
	}
	puts("CCI clock boundaries, missing clocks and rollback passed");
}

static void test_eld(void)
{
	u8 eld[] = { 1, 2, 10, 6, 15, 4, 1, 15, 0, 1 };

	for (unsigned i = 0; i < 256; i++) {
		eld[4] = i;
		assert(uke_dp_lpcm(eld, 6, 0x0b) == (i >= 13 && i <= 15));
		assert(uke_dp_lpcm(eld, 8, 0x13) == (i == 15));
		assert(!uke_dp_lpcm(eld, 6, 0x13));
	}
	eld[4] = 9;
	assert(!uke_dp_lpcm(eld, 8, 0x13));
	eld[4] = 15;
	eld[2] = 9;
	assert(!uke_dp_lpcm(eld, 8, 0x13));
	puts("DP LPCM SAD formats, channel allocation and truncation passed");
}

int main(void)
{
	test_pas();
	test_links();
	test_cci();
	test_eld();
}
