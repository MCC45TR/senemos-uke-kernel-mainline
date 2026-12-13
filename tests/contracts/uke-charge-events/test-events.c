#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct work_struct { bool queued; };
struct qcom_battmgr_uke_transaction { bool desynced, suspended, removing; int lock; };
struct qcom_battmgr_uke_protection { unsigned unused; };
struct device { int kobj; };
struct qcom_battmgr {
	struct work_struct protection_event_work;
	struct qcom_battmgr_uke_transaction transaction;
	int lock, variant;
	bool service_up;
	struct device *dev;
};

#define QCOM_BATTMGR_UKE 1
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define spin_lock_irqsave(lock, flags) do { (flags) = 1; assert(!*(lock)); ++*(lock); } while (0)
#define spin_unlock_irqrestore(lock, flags) do { assert((flags) == 1 && *(lock) == 1); --*(lock); } while (0)
#define mutex_lock(lock) do { assert(!*(lock)); ++*(lock); } while (0)
#define mutex_unlock(lock) do { assert(*(lock) == 1); --*(lock); } while (0)

static unsigned samples, notifications, dispatches;
static int read_result;
static void schedule_work(struct work_struct *work)
{
	if (!work->queued)
		++dispatches;
	work->queued = true;
}
static int qcom_battmgr_uke_protection_read(struct qcom_battmgr *battmgr,
					    struct qcom_battmgr_uke_protection *observation)
{
	assert(battmgr->lock == 1 && battmgr->transaction.lock == 0);
	(void)observation;
	++samples;
	return read_result;
}
static void sysfs_notify(int *object, void *group, const char *name)
{
	assert(object && !group && !strcmp(name, "uke_charge_protection_state"));
	++notifications;
}

#include "event-functions.h"

int main(void)
{
	struct device dev = {0};
	struct qcom_battmgr battmgr = { .dev = &dev, .service_up = true };
	qcom_battmgr_uke_queue_protection_event(&battmgr);
	assert(!dispatches && !samples && !notifications);
	battmgr.variant = QCOM_BATTMGR_UKE;
	for (unsigned event = 0; event < 100; ++event)
		qcom_battmgr_uke_queue_protection_event(&battmgr);
	assert(dispatches == 1 && !samples);
	battmgr.protection_event_work.queued = false;
	qcom_battmgr_uke_protection_event_worker(&battmgr.protection_event_work);
	assert(samples == 1 && notifications == 1 && dispatches == 1);
	bool *const gates[] = { &battmgr.transaction.desynced, &battmgr.transaction.suspended,
				&battmgr.transaction.removing };
	for (unsigned gate = 0; gate < sizeof(gates) / sizeof(gates[0]); ++gate) {
		*gates[gate] = true;
		qcom_battmgr_uke_queue_protection_event(&battmgr);
		qcom_battmgr_uke_protection_event_worker(&battmgr.protection_event_work);
		assert(dispatches == 1 && samples == 1 && notifications == 1);
		*gates[gate] = false;
	}
	battmgr.service_up = false;
	qcom_battmgr_uke_queue_protection_event(&battmgr);
	qcom_battmgr_uke_protection_event_worker(&battmgr.protection_event_work);
	assert(dispatches == 1 && samples == 1 && notifications == 1);
	battmgr.service_up = true;
	read_result = -EPIPE;
	qcom_battmgr_uke_protection_event_worker(&battmgr.protection_event_work);
	assert(samples == 2 && notifications == 1 && dispatches == 1);
	puts("Event coalescing, transport loss, suspend, removal and failed read cases passed.");
	return 0;
}
