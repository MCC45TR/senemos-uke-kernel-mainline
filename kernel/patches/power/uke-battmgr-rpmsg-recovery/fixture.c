// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

struct pmic_glink_session { unsigned int endpoint, charger; };
struct qcom_battmgr_uke_transaction {
	bool lock, pending, desynced, suspended, removing;
	struct pmic_glink_session ready_session, request_session;
	unsigned int response_len, raw_result;
};
struct qcom_battmgr {
	struct qcom_battmgr_uke_transaction transaction;
	struct { uint64_t invalidation_ns; } control;
	bool lock, service_up;
	int error;
};

#define lockdep_assert_held(lock) assert(*(lock))
#define spin_lock_irqsave(lock, flags) do { assert(!*(lock)); *(lock) = true; (flags) = 0; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { assert(*(lock)); *(lock) = false; (void)(flags); } while (0)

static uint64_t ktime_get_boottime_ns(void) { return 1234; }

#include "recovery.inc"

int main(void)
{
	struct qcom_battmgr manager = { .lock = true, .error = -110, .service_up = true };
	struct qcom_battmgr_uke_transaction *tx = &manager.transaction;
	struct pmic_glink_session previous = { .endpoint = 3, .charger = 7 };
	struct pmic_glink_session replacement = { .endpoint = 4, .charger = 8 };

	tx->desynced = true;
	tx->request_session = previous;
	tx->response_len = 24;
	tx->raw_result = 5;
	tx->ready_session = previous;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->ready_session.endpoint++;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->ready_session = previous;
	tx->ready_session.charger++;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->ready_session = (struct pmic_glink_session){0};
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->ready_session = replacement;
	tx->pending = true;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->pending = false;
	manager.service_up = false;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	manager.service_up = true;
	tx->suspended = true;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->suspended = false;
	tx->removing = true;
	assert(!qcom_battmgr_uke_recover_session(&manager));
	tx->removing = false;
	assert(manager.error == -110 && tx->desynced && tx->response_len == 24);
	assert(qcom_battmgr_uke_recover_session(&manager));
	assert(!tx->desynced && !tx->response_len && !tx->raw_result && !manager.error);
	assert(manager.control.invalidation_ns == 1234);
	assert(!qcom_battmgr_uke_recover_session(&manager));
	puts("Battery request quarantine clears only after transport and charger replacement");
	return 0;
}
