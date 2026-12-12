// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the patched driver functions with in-memory firmware responses. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(n) (1UL << (n))
#define BIT_ULL(n) (1ULL << (n))
#define U32_MAX UINT32_MAX
#include "definitions.h"

enum { TYPEC_DEVICE, TYPEC_HOST, TYPEC_SINK, TYPEC_PORT_DRD };
enum { BATTMGR_USB_PROPERTY_GET = 0x32, USB_ONLINE = 0, UKE_INPUT_SUSPEND_GET = 0x50 };
enum { UKE_OBSERVE_MIFC };
#define UCSI_CONSTAT(c, field) ((c)->field)
#define READ_ONCE(x) (x)
#define test_bit(n, ptr) (*(ptr) & BIT(n))
#define typec_get_data_role(p) (*(p))
#define dev_dbg(...) ((void)0)
#define lockdep_assert_held(p) ((void)0)
#define spin_lock_irqsave(p, f) ((f) = 0)
#define spin_unlock_irqrestore(p, f) ((void)(f))

struct ucsi;
struct ucsi_connector;
struct ops {
	bool (*contract_online)(struct ucsi *);
	int (*mifc_ready)(struct ucsi_connector *);
};
struct ucsi {
	struct ops *ops;
	unsigned long flags, quirks;
	u64 ntfy;
	unsigned int uke_init_retries;
	bool connector, online;
};
struct ucsi_connector {
	struct ucsi *ucsi;
	int num, *port, partner_altmode[1];
	struct { int data; } typec_cap;
	int CONNECTED, PWR_DIR, PARTNER_TYPE, PARTNER_FLAGS, PWR_OPMODE;
	bool partner, contract_status_ns;
};
struct qcom_battmgr_uke_transaction { bool mifc_uncertain; };
struct qcom_battmgr {
	struct qcom_battmgr_uke_transaction transaction;
	struct { bool wet_latched, faults, inhibit_uncertain; } protection;
};
struct qcom_battmgr_uke_observation { int kind; };
struct qcom_battmgr_uke_mifc_lease { bool proof_read; u32 proof_adapter_id; };
struct qcom_battmgr_uke_protection { bool moisture; };
static struct qcom_battmgr battery;
static u32 props[64];
static int sent, reads, fail_read, command_error, stale, shorted, detach;
static bool moisture;
static bool online(struct ucsi *u) { return u->online; }

static int ucsi_send_command(struct ucsi *u, u64 cmd, void *data, int len)
{
	assert(u->online && !u->flags && cmd == 0x02810009 && !data && !len);
	sent++;
	return command_error;
}

static struct qcom_battmgr_uke_observation
qcom_battmgr_uke_observation_begin(struct qcom_battmgr *b, int kind)
{
	assert(b == &battery);
	return (struct qcom_battmgr_uke_observation){ kind };
}

static int qcom_battmgr_uke_status_read(struct qcom_battmgr *b,
	const struct qcom_battmgr_uke_observation *obs, u32 op, u32 prop, u32 *v)
{
	assert(b == &battery && obs->kind == UKE_OBSERVE_MIFC);
	assert((op == 0x32 && !prop) || (op == 0x50 && prop < 64));
	assert(prop != 0x1b && prop != 0x1e);
	if (++reads == fail_read)
		return -EPIPE;
	*v = props[prop];
	return 0;
}

static int qcom_battmgr_uke_protection_read(struct qcom_battmgr *b,
	struct qcom_battmgr_uke_protection *out)
{
	assert(b == &battery);
	out->moisture = moisture;
	return 0;
}

static int qcom_battmgr_uke_oem_status_read(struct qcom_battmgr *b, u32 op, u32 prop, u32 *v)
{
	assert(b == &battery && op == 0x50 && prop == UKE_XM_CC_SHORT_VBUS);
	*v = shorted;
	return 0;
}

static int qcom_battmgr_uke_observation_check(struct qcom_battmgr *b,
	const struct qcom_battmgr_uke_observation *obs)
{
	assert(b == &battery && obs->kind == UKE_OBSERVE_MIFC);
	return stale ? -ESTALE : 0;
}

#include "functions.h"

static int ready(struct ucsi_connector *con)
{
	if (detach)
		con->ucsi->flags |= BIT(EVENT_PENDING);
	return qcom_battmgr_uke_mifc_preflight(&battery);
}

#define BLOCK(field, value) do { \
	__typeof__(field) old = (field); \
	(field) = (value); \
	reads = 0; \
	(void)ucsi_uke_mifc_host(&con); \
	assert(!sent); \
	(field) = old; \
} while (0)

int main(void)
{
	struct ops ops = { online, ready };
	struct ucsi u = { .ops = &ops, .online = true, .quirks = UCSI_UKE_MIPPS,
			  .ntfy = UCSI_ENABLE_NTFY_CONNECTOR_CHANGE };
	int role = TYPEC_DEVICE;
	struct ucsi_connector con = { .ucsi = &u, .num = 1, .port = &role, .partner = true,
		.typec_cap.data = TYPEC_PORT_DRD, .contract_status_ns = true,
		.CONNECTED = 1, .PWR_DIR = TYPEC_SINK, .PARTNER_TYPE = 1, .PWR_OPMODE = 3 };
	struct qcom_battmgr_uke_mifc_lease lease = {0};
	struct qcom_battmgr_uke_observation obs = { UKE_OBSERVE_MIFC };

	assert(UKE_XM_MIFC_SVID == 0x2717 && UKE_XM_ADAPTER_SVID == 0x1e);
	assert(UKE_XM_MIFC_PEER_RESULT == 0x19 && UKE_XM_MIFC_AUTHENTICATION == 0x18);
	props[0] = props[4] = 1;
	props[8] = 6;
	props[0x1c] = 32;
	assert(ucsi_uke_mifc_host(&con) == -EBUSY && !sent);
	props[0x20] = 0x2d12c;
	BLOCK(con.partner, false);
	BLOCK(con.CONNECTED, 0);
	BLOCK(con.contract_status_ns, false);
	BLOCK(con.PWR_DIR, 1);
	BLOCK(con.PARTNER_TYPE, 2);
	BLOCK(con.PWR_OPMODE, 1);
	BLOCK(con.typec_cap.data, 0);
	BLOCK(con.partner_altmode[0], 1);
	for (int i = 1; i <= 255; i++)
		BLOCK(con.PARTNER_FLAGS, i);
	BLOCK(role, TYPEC_HOST);
	BLOCK(u.online, false);
	BLOCK(u.ntfy, 0);
	BLOCK(u.flags, 1);
	BLOCK(props[0], 0);
	BLOCK(props[4], 0);
	BLOCK(props[8], 5);
	BLOCK(props[8], 9);
	BLOCK(props[0x1c], 0);
	BLOCK(props[0x13], 1);
	BLOCK(props[0x1f], 1);
	BLOCK(battery.transaction.mifc_uncertain, true);
	BLOCK(battery.protection.wet_latched, true);
	BLOCK(battery.protection.faults, true);
	BLOCK(battery.protection.inhibit_uncertain, true);
	BLOCK(moisture, true);
	BLOCK(shorted, 1);
	BLOCK(stale, 1);
	for (int i = 1; i <= 8; i++)
		BLOCK(fail_read, i);
	BLOCK(detach, 1);
	u.flags = 0;
	for (int i = 0; i < 3; i++) {
		command_error = (int[]){ 0, -ETIMEDOUT, -EBUSY }[i];
		assert(ucsi_uke_mifc_host(&con) == 0 && sent == i + 1);
	}
	assert(qcom_battmgr_uke_mifc_check_id(&battery, &lease, &obs) == -ENODATA);
	props[0x1d] = 0x12345678;
	assert(!qcom_battmgr_uke_mifc_check_id(&battery, &lease, &obs));
	lease.proof_read = true;
	assert(!qcom_battmgr_uke_mifc_check_id(&battery, &lease, &obs));
	props[0x1d]++;
	assert(qcom_battmgr_uke_mifc_check_id(&battery, &lease, &obs) == -ESTALE);
	assert(!ucsi_uke_retry_init(&u, -EPIPE));
	u.online = false;
	assert(!ucsi_uke_retry_init(&u, -ETIMEDOUT));
	u.online = true;
	u.connector = true;
	assert(!ucsi_uke_retry_init(&u, -ETIMEDOUT));
	u.connector = false;
	u.quirks = 0;
	assert(!ucsi_uke_retry_init(&u, -ETIMEDOUT));
	u.quirks = UCSI_UKE_MIPPS;
	for (int i = 0; i < 3; i++)
		assert(ucsi_uke_retry_init(&u, -ETIMEDOUT));
	assert(!ucsi_uke_retry_init(&u, -ETIMEDOUT));
	puts("Uke MiPPS role, pack, attachment, adapter and PPM timeout checks passed");
}
