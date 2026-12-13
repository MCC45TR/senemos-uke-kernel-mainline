#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
source_file=${1:?Pass the prepared pmic_glink_altmode.c}
work=$(mktemp -d)
trap 'rm -r -- "$work"' EXIT
awk '/^#define (ALTMODE_EVENT_COUNT|ALTMODE_PAN_ACK|MUX_CTRL_STATE|UKE_ALTMODE_(SAFE|ROUTE)_RETR)/ { print }' "$source_file" > "$work/constants.inc"
awk '
     /^static struct pmic_glink_altmode_event \*$/ { copy = 1 }
     /^static enum typec_orientation pmic_glink_altmode_orientation\(/ { copy = 0; found = 1 }
     copy { print }
     END { if (!found) exit 1 }' "$source_file" > "$work/function.inc"
cat > "$work/check.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "constants.inc"
typedef unsigned long u64;
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; };
#define to_delayed_work(ptr) ((struct delayed_work *)(ptr))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define spin_lock_irqsave(lock, flags) ((flags) = 0, assert(!*(lock)), *(lock) = 1)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags), assert(*(lock)), *(lock) = 0)
#define lockdep_assert_held(lock) assert(*(lock))
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define msecs_to_jiffies(ms) (ms)
#define dev_dbg(...) ((void)0)
#define dev_err_ratelimited(...) (++errors)
#define cond_resched() ((void)0)
#define complete_all(done) ((void)(done))
#define system_freezable_wq NULL
#define EVENT_CAPACITY 32
#define USB_TYPEC_DP_SID 0xff01
#define USB_TYPEC_TBT_SID 0x8087
enum { connector_status_unknown, connector_status_disconnected, connector_status_connected };
struct pmic_glink_altmode;
struct pmic_glink_altmode_event {
    u64 generation;
    unsigned int svid, orientation, mode, hpd_state, hpd_irq, mux_ctrl, tbt_data, acknowledgements;
};
struct pmic_glink_altmode_fifo {
    struct pmic_glink_altmode_event events[EVENT_CAPACITY];
    unsigned int head, count;
};
struct pmic_glink_altmode_port {
    struct work_struct ack_work;
    struct delayed_work work;
    struct pmic_glink_altmode *altmode;
    struct pmic_glink_altmode_fifo received, acknowledged;
    struct pmic_glink_altmode_event route_retry;
    unsigned int route_retries, index;
    bool resync_pending, safe_retry_pending;
    u64 safe_retry_generation;
    unsigned int orientation, svid, mode, hpd_state, hpd_irq, mux_ctrl, tbt_data;
    int hpd_status;
    void *typec_switch;
};
struct pmic_glink_altmode {
    u64 generation;
    bool online, stopping, quarantined, uke, pending;
    int event_lock, pan_ack, request_error;
    struct pmic_glink_altmode_port ports[1];
};
static struct pmic_glink_altmode am;
#define port am.ports[0]
static unsigned int acks, errors, scheduled, ups, downs, switches, attempts, last_route;
static unsigned int busy_count, fail_switch_at, replace_at;
static bool acknowledge_replacement;
static int hard_error, ack_error;
static void pmic_glink_altmode_queue(struct pmic_glink_altmode_port *p,
				    struct pmic_glink_altmode_event *event);
static void pmic_glink_altmode_ack_worker(struct work_struct *work);
static void receive_event(unsigned int route, bool irq)
{
    struct pmic_glink_altmode_event event = {
        .mux_ctrl = route, .orientation = 1, .hpd_irq = irq,
        .svid = route == 3 ? USB_TYPEC_DP_SID : 0, .hpd_state = route == 3,
    };

    pmic_glink_altmode_queue(&port, &event);
}
static void accept(void)
{
    pmic_glink_altmode_ack_worker(&port.ack_work);
}
static void queue_event(unsigned int route)
{
    receive_event(route, false);
    accept();
}
static void mod_delayed_work(void *wq, struct delayed_work *work, unsigned int delay)
{
    assert(!wq && work == &port.work && (delay == 0 || delay == 100));
    assert(am.event_lock);
    if (delay)
        ++scheduled;
}
static void queue_work(void *wq, struct work_struct *work)
{
    assert(!wq && work == &port.ack_work && am.event_lock);
}
static void pmic_glink_altmode_hpd_notify(struct pmic_glink_altmode_port *p, int status, bool force)
{
    if (p->altmode->uke && !force && p->hpd_status == status)
        return;
    p->hpd_status = status;
    if (status == connector_status_connected)
        ++ups;
    else
        ++downs;
}
static int pmic_glink_altmode_request(struct pmic_glink_altmode *owner, unsigned int cmd, unsigned int index)
{
    assert(owner == &am && cmd == ALTMODE_PAN_ACK && index == port.index);
    assert(!am.event_lock);
    ++acks;
    return ack_error;
}
static int typec_switch_set(void *sw, unsigned int orientation)
{
    assert(!sw && orientation == 1);
    return ++switches == fail_switch_at ? -EBUSY : 0;
}
static int apply(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p, unsigned int route)
{
    assert(owner == &am && p == &port);
    ++attempts;
    last_route = route;
    assert(!am.event_lock);
    if (attempts == replace_at) {
        receive_event(MUX_CTRL_STATE_USB3_ONLY, false);
        if (acknowledge_replacement)
            accept();
    }
    return attempts <= busy_count ? -EBUSY : hard_error;
}
static int pmic_glink_altmode_safe(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p)
{
    return apply(owner, p, MUX_CTRL_STATE_NO_CONN);
}
static int pmic_glink_altmode_enable_dp(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p,
                                      unsigned int mode, bool hpd, bool irq)
{
    assert(!mode && hpd);
    (void)irq;
    return apply(owner, p, 3);
}
static int pmic_glink_altmode_enable_tbt(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p)
{
    return apply(owner, p, 5);
}
static int pmic_glink_altmode_enable_usb4(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p)
{
    return apply(owner, p, 4);
}
static int pmic_glink_altmode_enable_usb(struct pmic_glink_altmode *owner, struct pmic_glink_altmode_port *p)
{
    return apply(owner, p, MUX_CTRL_STATE_USB3_ONLY);
}
#undef port
#include "function.inc"
#define port am.ports[0]
static void run(void) { pmic_glink_altmode_worker(&port.work.work); }
static void reset(void)
{
    am = (struct pmic_glink_altmode) {.online = true, .uke = true, .generation = 7};
    port = (struct pmic_glink_altmode_port) {.altmode = &am, .hpd_status = connector_status_connected,
                                           .orientation = 1, .svid = USB_TYPEC_DP_SID, .mux_ctrl = 3};
    acks = errors = scheduled = ups = downs = switches = attempts = 0;
    last_route = busy_count = fail_switch_at = replace_at = 0;
    acknowledge_replacement = true;
    hard_error = ack_error = 0;
}
#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "Dock route failed: %s\n", #condition); return 1; } } while (0)
int main(void)
{
    reset(); busy_count = 2; queue_event(MUX_CTRL_STATE_NO_CONN);
    run(); run(); run(); run();
    CHECK(acks == 1 && attempts == 3 && scheduled == 2 && downs == 1 && !errors);

    reset(); busy_count = 2; queue_event(3);
    run(); run(); run(); run();
    CHECK(acks == 1 && ups == 1 && downs == 1 && attempts == 3 && scheduled == 2 && !errors);

    reset(); busy_count = 1; queue_event(MUX_CTRL_STATE_NO_CONN);
    run(); queue_event(3); run(); run();
    CHECK(acks == 2 && last_route == 3 && attempts == 2 && scheduled == 1 && ups == 1 && !errors);

    reset(); busy_count = 100; queue_event(MUX_CTRL_STATE_NO_CONN);
    for (unsigned int i = 0; i < 15; ++i)
        run();
    CHECK(acks == 1 && attempts == 11 && scheduled == 10 && downs == 1 && errors == 1);

    reset(); hard_error = -EIO; queue_event(3); run(); run();
    CHECK(acks == 1 && errors == 1 && !scheduled && attempts == 1);

    reset(); am.uke = false; busy_count = 1; queue_event(MUX_CTRL_STATE_NO_CONN); run(); run();
    CHECK(acks == 1 && errors == 1 && !scheduled && attempts == 1);

    reset(); fail_switch_at = 1; queue_event(3); run(); run();
    CHECK(acks == 1 && switches == 2 && attempts == 1 && scheduled == 1 && ups == 1 && !errors);

    reset(); busy_count = 1; replace_at = 2; queue_event(3); run(); run(); run();
    CHECK(acks == 2 && attempts == 3 && last_route == MUX_CTRL_STATE_USB3_ONLY && !ups && !errors);

    reset(); busy_count = 1; queue_event(3); run(); ++am.generation; run();
    CHECK(acks == 1 && attempts == 1 && !ups && !errors);

    reset(); busy_count = 1; queue_event(3); run(); am.stopping = true; run();
    CHECK(acks == 1 && scheduled == 1 && last_route == MUX_CTRL_STATE_NO_CONN && !ups && !errors);

    reset(); ack_error = -EIO; queue_event(3); run();
    CHECK(acks == 1 && !attempts && !scheduled && !ups);

    reset(); busy_count = 1; queue_event(MUX_CTRL_STATE_USB3_ONLY); run(); run();
    CHECK(acks == 1 && scheduled == 1 && last_route == MUX_CTRL_STATE_USB3_ONLY && !ups && !errors);
    reset(); busy_count = 1; queue_event(3); run();
    receive_event(MUX_CTRL_STATE_USB3_ONLY, false);
    run();
    CHECK(acks == 1 && attempts == 1 && !ups && !errors);
    accept(); run();
    CHECK(acks == 2 && attempts == 2 && last_route == MUX_CTRL_STATE_USB3_ONLY && !ups && !errors);

    reset(); busy_count = 1; replace_at = 2; acknowledge_replacement = false;
    queue_event(3); run(); run();
    CHECK(acks == 1 && attempts == 2 && !ups && !errors);
    accept(); run();
    CHECK(acks == 2 && attempts == 3 && last_route == MUX_CTRL_STATE_USB3_ONLY && !ups && !errors);

    reset(); port.hpd_status = connector_status_disconnected; busy_count = 1;
    receive_event(3, true); receive_event(3, true); accept(); run(); run();
    CHECK(acks == 2 && attempts == 2 && scheduled == 1 && ups == 1 && !errors);

    puts("15 dock route cases passed (attach, detach, cancellation and timeout).");
}
C
"${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I "$work" "$work/check.c" -o "$work/check"
"$work/check"
