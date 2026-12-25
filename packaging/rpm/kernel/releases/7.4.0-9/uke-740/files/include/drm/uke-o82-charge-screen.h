/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_O82_CHARGE_SCREEN_H
#define UKE_O82_CHARGE_SCREEN_H

#include <linux/types.h>

struct notifier_block;

enum uke_o82_charge_screen_state {
	UKE_O82_CHARGE_SCREEN_UNKNOWN,
	UKE_O82_CHARGE_SCREEN_UNBLANK,
	UKE_O82_CHARGE_SCREEN_BLANK,
};

struct uke_o82_charge_screen_event {
	enum uke_o82_charge_screen_state state;
	u64 sequence;
	u64 changed_ns;
};

/* Callbacks must copy the event without calling back into the panel. */
void uke_o82_charge_screen_publish(enum uke_o82_charge_screen_state state);
int uke_o82_charge_screen_register(struct notifier_block *nb);
void uke_o82_charge_screen_unregister(struct notifier_block *nb);

#endif
