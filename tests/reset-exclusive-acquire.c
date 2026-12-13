/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

struct reset_controller_dev {
	struct reset_control *reset_control_head;
	bool lock;
};

struct reset_control {
	struct reset_controller_dev *rcdev;
	struct reset_control *list;
	unsigned int id;
	bool acquired;
	bool lock;
	int srcu;
};

static struct reset_controller_dev provider;
static struct reset_control *contender;
static int contender_result;

struct fake_guard {
	bool *lock;
	bool body;
};

static int reset_control_acquire(struct reset_control *rstc);

static struct fake_guard lock_take(bool *lock)
{
	assert(!*lock);
	*lock = true;
	return (struct fake_guard){ .lock = lock, .body = true };
}

static void lock_drop(struct fake_guard *guard)
{
	assert(*guard->lock);
	*guard->lock = false;
	if (guard->lock == &provider.lock && contender) {
		struct reset_control *peer = contender;

		contender = NULL;
		contender_result = reset_control_acquire(peer);
	}
}

#define guard(name) guard_##name
#define guard_mutex(lock) \
	struct fake_guard __attribute__((cleanup(lock_drop))) mutex_guard = lock_take(lock)
#define guard_srcu(lock) (void)(lock)
#define scoped_guard(name, pointer) \
	for (struct fake_guard __attribute__((cleanup(lock_drop))) scoped = lock_take(pointer); \
	     scoped.body; scoped.body = false)
#define list_for_each_entry(entry, head, link) \
	for ((entry) = *(head); (entry); (entry) = (entry)->link)
#define srcu_dereference(pointer, srcu) ((void)(srcu), (pointer))
#define WARN_ON(condition) (condition)
#define IS_ERR(control) (false)
#define reset_control_is_array(control) (false)
#define rstc_to_array(control) (control)
#define reset_control_array_acquire(control) ((void)(control), -EINVAL)

#include "actual-reset-acquire.inc"

int main(void)
{
	struct reset_control peer = { .rcdev = &provider, .id = 7 };
	struct reset_control owner = { .rcdev = &provider, .id = 7, .list = &peer };
	struct reset_control other = { .rcdev = &provider, .id = 8, .list = &owner };
	struct reset_control absent = { 0 };

	provider.reset_control_head = &other;
	assert(reset_control_acquire(&absent) == -ENODEV);
	assert(!reset_control_acquire(NULL));
	contender = &peer;
	assert(!reset_control_acquire(&owner));
	assert(!contender && !provider.lock && !owner.lock && !peer.lock);
	assert(owner.acquired);
#ifdef EXPECT_DUPLICATE
	assert(!contender_result && peer.acquired);
	puts("Original reset acquire lets two handles on one line win.");
#else
	assert(contender_result == -EBUSY && !peer.acquired);
	assert(!reset_control_acquire(&owner));
	assert(!reset_control_acquire(&other));
	owner.acquired = false;
	assert(!reset_control_acquire(&peer));
	assert(reset_control_acquire(&owner) == -EBUSY);
	puts("Reset acquire hands one physical line to at most one handle.");
#endif
	return 0;
}
