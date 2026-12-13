// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef unsigned long long u64;

#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define EXPORT_SYMBOL_GPL(name)

struct mutex { bool held; };
#define DEFINE_MUTEX(name) struct mutex name

static void mutex_lock(struct mutex *lock)
{
    assert(!lock->held);
    lock->held = true;
}

static void mutex_unlock(struct mutex *lock)
{
    assert(lock->held);
    lock->held = false;
}

struct notifier_block {
    int (*notifier_call)(struct notifier_block *, unsigned long, void *);
};
struct blocking_notifier_head { struct notifier_block *listener; };
#define BLOCKING_NOTIFIER_HEAD(name) struct blocking_notifier_head name

static int blocking_notifier_chain_register(struct blocking_notifier_head *chain,
                                            struct notifier_block *nb)
{
    if (chain->listener)
        return -EEXIST;
    chain->listener = nb;
    return 0;
}

static void blocking_notifier_chain_unregister(struct blocking_notifier_head *chain,
                                               struct notifier_block *nb)
{
    assert(chain->listener == nb);
    chain->listener = NULL;
}

static void blocking_notifier_call_chain(struct blocking_notifier_head *chain,
                                         unsigned long state, void *data)
{
    if (chain->listener)
        chain->listener->notifier_call(chain->listener, state, data);
}

static u64 now = 100;

static u64 ktime_get_boottime_ns(void)
{
    return now;
}

#include "charge-screen.h"
#include "provider.inc"

struct device_node { unsigned int unused; };
struct o82_panel {
    struct mutex lock, touch_lock;
    bool charge_screen, removing;
};

static struct device_node selector, native, legacy;
static bool uke_board, selector_present;
static int panel_count;
static struct device_node *selected;

static bool of_machine_is_compatible(const char *name)
{
    assert(!strcmp(name, "xiaomi,uke"));
    return uke_board;
}

static struct device_node *of_find_node_by_path(const char *path)
{
    assert(!strcmp(path, "/soc/charge-screen"));
    return selector_present ? &selector : NULL;
}

static int of_property_count_u32_elems(struct device_node *node, const char *name)
{
    assert(node == &selector && !strcmp(name, "panel"));
    return panel_count;
}

static struct device_node *of_parse_phandle(struct device_node *node,
                                           const char *name, int index)
{
    assert(node == &selector && !strcmp(name, "panel") && !index);
    return selected;
}

static void of_node_put(struct device_node *node) {}

#include "panel.inc"

struct device { int kobj; };
struct qcom_battmgr_uke_transaction { struct mutex lock; bool removing; };
struct qcom_battmgr {
    struct notifier_block charge_screen_nb;
    struct uke_o82_charge_screen_event charge_screen;
    struct qcom_battmgr_uke_transaction transaction;
    struct device *dev;
};

#define spin_lock_irqsave(lock, flags) do { (flags) = 0; mutex_lock(lock); } while (0)
#define spin_unlock_irqrestore(lock, flags) do { (void)(flags); mutex_unlock(lock); } while (0)
static struct device device;
static struct qcom_battmgr battmgr = { .dev = &device };
static unsigned int notifications;

static void sysfs_notify(int *kobj, const char *group, const char *name)
{
    assert(kobj == &device.kobj && !group && !strcmp(name, "uke_charge_screen"));
    assert(!battmgr.transaction.lock.held);
    notifications++;
}

#include "battery.inc"

static void check(enum uke_o82_charge_screen_state state, u64 sequence,
                  u64 stamp, unsigned int count)
{
    assert(battmgr.charge_screen.state == state);
    assert(battmgr.charge_screen.sequence == sequence);
    assert(battmgr.charge_screen.changed_ns == stamp);
    assert(notifications == count);
}

int main(void)
{
    struct o82_panel panel = {0}, other = {0};
    struct notifier_block *nb = &battmgr.charge_screen_nb;

    assert(!o82_is_charge_screen(&native));
    uke_board = true;
    assert(!o82_is_charge_screen(&native));
    selector_present = true;
    assert(!o82_is_charge_screen(&native));
    panel_count = 3;
    selected = &native;
    assert(!o82_is_charge_screen(&native));
    panel_count = 1;
    selected = NULL;
    assert(!o82_is_charge_screen(&native));
    selected = &legacy;
    assert(!o82_is_charge_screen(&native));
    selected = &native;
    panel.charge_screen = o82_is_charge_screen(&native);
    assert(panel.charge_screen && !o82_is_charge_screen(&legacy));

    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_UNBLANK);
    nb->notifier_call = qcom_battmgr_uke_charge_screen_changed;
    assert(!uke_o82_charge_screen_register(nb));
    check(UKE_O82_CHARGE_SCREEN_UNBLANK, 1, 100, 1);
    assert(uke_o82_charge_screen_register(nb) == -EEXIST);
    now = 200;
    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_UNBLANK);
    o82_set_charge_screen(&other, UKE_O82_CHARGE_SCREEN_BLANK);
    check(UKE_O82_CHARGE_SCREEN_UNBLANK, 1, 100, 1);
    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_BLANK);
    check(UKE_O82_CHARGE_SCREEN_BLANK, 2, 200, 2);
    now = 300;
    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_UNKNOWN);
    check(UKE_O82_CHARGE_SCREEN_UNKNOWN, 3, 300, 3);
    now = 400;
    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_UNBLANK);
    check(UKE_O82_CHARGE_SCREEN_UNBLANK, 4, 400, 4);
    now = 500;
    o82_begin_remove(&panel);
    o82_set_charge_screen(&panel, UKE_O82_CHARGE_SCREEN_UNBLANK);
    check(UKE_O82_CHARGE_SCREEN_UNKNOWN, 5, 500, 5);
    battmgr.transaction.removing = true;
    uke_o82_charge_screen_publish(UKE_O82_CHARGE_SCREEN_BLANK);
    check(UKE_O82_CHARGE_SCREEN_UNKNOWN, 5, 500, 5);
    uke_o82_charge_screen_unregister(nb);
    uke_o82_charge_screen_publish(UKE_O82_CHARGE_SCREEN_UNBLANK);
    check(UKE_O82_CHARGE_SCREEN_UNKNOWN, 5, 500, 5);
    puts("O82 charge screen: exact selection, late subscriber, deduplication, blank/unblank and teardown passed.");
}
