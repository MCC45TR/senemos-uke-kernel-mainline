// SPDX-License-Identifier: GPL-2.0-only
#include <linux/export.h>
#include <linux/ktime.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <drm/uke-o82-charge-screen.h>

/* Keep the cache in DRM core so the early battery driver need not load
 * the panel or display controller modules to subscribe.
 */
static DEFINE_MUTEX(o82_charge_screen_lock);
static BLOCKING_NOTIFIER_HEAD(o82_charge_screen_notifiers);
static struct uke_o82_charge_screen_event o82_charge_screen;

void uke_o82_charge_screen_publish(enum uke_o82_charge_screen_state state)
{
	mutex_lock(&o82_charge_screen_lock);
	if (o82_charge_screen.state != state) {
		o82_charge_screen.state = state;
		o82_charge_screen.sequence++;
		o82_charge_screen.changed_ns = ktime_get_boottime_ns();
		blocking_notifier_call_chain(&o82_charge_screen_notifiers, state,
					     &o82_charge_screen);
	}
	mutex_unlock(&o82_charge_screen_lock);
}
EXPORT_SYMBOL_GPL(uke_o82_charge_screen_publish);

int uke_o82_charge_screen_register(struct notifier_block *nb)
{
	int ret;

	mutex_lock(&o82_charge_screen_lock);
	ret = blocking_notifier_chain_register(&o82_charge_screen_notifiers, nb);
	if (!ret)
		nb->notifier_call(nb, o82_charge_screen.state, &o82_charge_screen);
	mutex_unlock(&o82_charge_screen_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(uke_o82_charge_screen_register);

void uke_o82_charge_screen_unregister(struct notifier_block *nb)
{
	mutex_lock(&o82_charge_screen_lock);
	blocking_notifier_chain_unregister(&o82_charge_screen_notifiers, nb);
	mutex_unlock(&o82_charge_screen_lock);
}
EXPORT_SYMBOL_GPL(uke_o82_charge_screen_unregister);
