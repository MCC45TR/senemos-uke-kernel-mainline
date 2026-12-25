// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
enum qca_btsoc_type { QCA_WCN3950, QCA_WCN3988, QCA_WCN3990, QCA_WCN3991, QCA_WCN3998, QCA_WCN6750, QCA_WCN6855 };
enum { HCI_UART_PROTO_READY, QCA_INIT_SPEED };
struct power { bool vregs_on, pwrseq; };
struct qca_serdev { bool bt_en, sw_ctrl; struct power *bt_power; struct { bool of_node; } dev; };
struct hci_uart { struct qca_serdev *serdev; enum qca_btsoc_type soc; unsigned flags; };
#define qca_soc_type(hu) ((hu)->soc)
#define serdev_device_get_drvdata(s) (s)
#define of_device_is_compatible(n, s) ((n) && !strcmp((s), "xiaomi,uke-wcn6750-bt"))
#define bt_dev_dbg(h, f, s) assert(s)
#define bt_dev_err(h, ...) ((void)0)
static int opens, closes, ticks, serial, fail_enable, fail_open, pulses, speed, flow, toggles;
static bool cold;
static bool test_and_clear_bit(unsigned b, unsigned *f)
{
	bool old = !!(*f & (1u << b));
	*f &= ~(1u << b);
	return old;
}
static void set_bit(unsigned b, unsigned *f) { *f |= 1u << b; }
static void serdev_device_close(struct qca_serdev *s)
{
	assert(s && serial == 1);
	serial = 0;
	closes++;
}
static int serdev_device_open(struct qca_serdev *s)
{
	assert(s && !serial && (!cold || ticks == 100));
	opens++;
	if (fail_open)
		return -EIO;
	serial = 1;
	return 0;
}
static int qca_regulator_enable(struct qca_serdev *s)
{
	assert(!serial);
	if (fail_enable)
		return -EAGAIN;
	s->bt_power->vregs_on = true;
	return 0;
}
static void msleep(int t) { assert(t == 50 && (!cold || !serial)); ticks += t; }
static void gpiod_set_value_cansleep(bool gpio, int val)
{
	assert(gpio && ticks == val * 50 && (!cold || !serial));
	toggles++;
}
static bool gpiod_get_value_cansleep(bool gpio) { assert(ticks == 100); return gpio; }
static void host_set_baudrate(struct hci_uart *h, int rate) { assert(h && serial && rate == 2400); }
static int qca_send_power_pulse(struct hci_uart *h, bool up)
{
	assert(h && serial && up == (pulses == 1));
	pulses++;
	return 0;
}
static void qca_set_speed(struct hci_uart *h, int kind)
{
	assert(serial && kind == QCA_INIT_SPEED && (h->flags & 1));
	speed++;
}
static void hci_uart_set_flow_control(struct hci_uart *h, bool stop)
{
	assert(serial && h && !stop && speed == 1);
	flow++;
}
static int qca_port_reopen(struct hci_uart *h)
{
	assert(!cold);
	serdev_device_close(h->serdev);
	assert(!serdev_device_open(h->serdev));
	hci_uart_set_flow_control(h, false);
	return 0;
}
#include "serial.inc"
static void reset(void)
{
	opens = closes = ticks = fail_enable = fail_open = pulses = speed = flow = toggles = 0;
	serial = 1;
}
int main(void)
{
	struct power p = {0};
	struct qca_serdev s = {true, true, &p, {true}};
	struct hci_uart h = {&s, QCA_WCN6750, 1};
	cold = true;
	reset();
	fail_enable = 1;
	assert(qca_regulator_init(&h) == -EAGAIN);
	assert(!serial && !h.flags && closes == 1 && !opens && !toggles);
	fail_enable = 0;
	fail_open = 1;
	assert(qca_regulator_init(&h) == -EIO);
	assert(!serial && !h.flags && closes == 1 && opens == 1 && toggles == 2);
	fail_open = ticks = 0;
	p.vregs_on = false;
	assert(!qca_regulator_init(&h));
	assert(serial && h.flags && closes == 1 && opens == 2 && toggles == 4 && !pulses && flow);
	reset();
	assert(!qca_regulator_init(&h));
	assert(serial && h.flags && opens == 1 && closes == 1 && flow && toggles == 2);
	cold = false;
	reset();
	s.dev.of_node = false;
	p.vregs_on = false;
	assert(!qca_regulator_init(&h));
	assert(serial && h.flags && opens == 2 && closes == 2 && toggles == 2 && flow);
	s.dev.of_node = true;
	p.pwrseq = true;
	assert(!qca_reset_with_closed_port(&h));
	reset();
	p.pwrseq = p.vregs_on = false;
	s.bt_en = false;
	assert(!qca_reset_with_closed_port(&h));
	h.soc = QCA_WCN3990;
	assert(!qca_regulator_init(&h));
	assert(opens == 2 && closes == 2 && !ticks && pulses == 2 && flow);
	h.serdev = NULL;
	assert(!qca_reset_with_closed_port(&h));
	puts("PASS Uke closed RX, enable/open retry, warm reset, pwrseq and legacy UART paths");
}
