// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual route worker with a virtual workqueue and PHY owner. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum { MUX_CTRL_STATE_NO_CONN, MUX_CTRL_STATE_USB3_ONLY, MUX_CTRL_STATE_TUNNELING };
enum { USB_TYPEC_DP_SID = 10, USB_TYPEC_TBT_SID };
enum { connector_status_unknown, connector_status_connected, connector_status_disconnected };
struct work_struct { int unused; };
struct pmic_glink_altmode_event {
	unsigned int generation, orientation, svid, mode, hpd_state, hpd_irq, mux_ctrl, tbt_data;
};
struct pmic_glink_altmode_fifo {
	unsigned int head, count;
	struct pmic_glink_altmode_event events[2];
};
struct pmic_glink_altmode {
	bool online, stopping, quarantined, uke;
	unsigned int generation;
};
struct pmic_glink_altmode_port {
	struct work_struct work;
	struct pmic_glink_altmode *altmode;
	struct pmic_glink_altmode_fifo received, acknowledged;
	struct pmic_glink_altmode_event route_retry;
	bool resync_pending;
	unsigned int orientation, svid, mode, hpd_state, hpd_irq, mux_ctrl, tbt_data;
	unsigned int hpd_status, route_retries;
};

static unsigned int elapsed, next_delay, release_ms, attempts, failures;
static int result;
static struct pmic_glink_altmode controller;
static struct pmic_glink_altmode_port port;

static int route(void)
{
	attempts++;
	return elapsed < release_ms ? -EBUSY : result;
}

#define to_delayed_work(ptr) (ptr)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define pmic_glink_altmode_fifo_pop(fifo) ((fifo)->count--)
#define pmic_glink_altmode_hpd_notify(p, status, force) \
	do { (void)(force); (p)->hpd_status = (status); } while (0)
#define typec_switch_set(...) 0
#define pmic_glink_altmode_safe(...) route()
#define pmic_glink_altmode_enable_dp(...) route()
#define pmic_glink_altmode_enable_usb(...) route()
#define pmic_glink_altmode_enable_usb4(...) route()
#define pmic_glink_altmode_enable_tbt(...) route()
#define dev_dbg(...) ((void)0)
#define dev_err_ratelimited(...) (failures++)
#define mod_delayed_work(queue, work, delay) (next_delay = (delay))
#define msecs_to_jiffies(ms) (ms)
#include "worker.h"

static void start(unsigned int mode, unsigned int release, int status)
{
	elapsed = next_delay = attempts = failures = 0;
	release_ms = release;
	result = status;
	controller = (struct pmic_glink_altmode){ .online = true, .uke = true };
	port = (struct pmic_glink_altmode_port){ .altmode = &controller };
	port.acknowledged.events[0].mux_ctrl = mode;
	port.acknowledged.count = 1;
	pmic_glink_altmode_worker(&port.work);
}

static void advance(void)
{
	assert(next_delay && attempts < 25);
	elapsed += next_delay;
	next_delay = 0;
	pmic_glink_altmode_worker(&port.work);
}

static void drain(void)
{
	while (next_delay)
		advance();
}

int main(void)
{
	start(MUX_CTRL_STATE_NO_CONN, 0, 0);
	assert(attempts == 1 && !next_delay && !failures);
	start(MUX_CTRL_STATE_NO_CONN, 350, 0);
	drain();
	assert(elapsed == 400 && attempts == 5 && !failures);
	start(MUX_CTRL_STATE_USB3_ONLY, 7000, 0);
	drain();
	assert(elapsed == 1000 && attempts == 11 && failures == 1);
	start(MUX_CTRL_STATE_NO_CONN, 0, -EIO);
	assert(!next_delay && failures == 1);

	/* The DP audio completion wait may outlive the fast retry window. */
	start(MUX_CTRL_STATE_NO_CONN, 1250, 0);
	drain();
	assert(!failures && elapsed >= release_ms && !port.route_retries);
	start(MUX_CTRL_STATE_NO_CONN, 5100, 0);
	drain();
	assert(!failures && elapsed >= release_ms && elapsed <= 6000);
	start(MUX_CTRL_STATE_NO_CONN, 7000, 0);
	drain();
	assert(failures == 1 && elapsed == 6000 && !port.route_retries);

	start(MUX_CTRL_STATE_NO_CONN, 7000, 0);
	while (elapsed < 1000)
		advance();
	assert(next_delay);
	controller.generation++;
	advance();
	assert(attempts == 11 && !next_delay && !failures);

	start(MUX_CTRL_STATE_NO_CONN, 7000, 0);
	while (elapsed < 1000)
		advance();
	port.received.count = 1;
	advance();
	assert(attempts == 11 && !next_delay && !failures);

	start(MUX_CTRL_STATE_NO_CONN, 7000, 0);
	while (elapsed < 1000)
		advance();
	port.acknowledged.events[0].mux_ctrl = MUX_CTRL_STATE_USB3_ONLY;
	port.acknowledged.count = 1;
	next_delay = 0;
	release_ms = 0;
	pmic_glink_altmode_worker(&port.work);
	assert(port.mux_ctrl == MUX_CTRL_STATE_USB3_ONLY);
	assert(attempts == 12 && !next_delay && !failures);
	puts("Type-C route worker: detach and firmware supersession passed");
}
