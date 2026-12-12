// SPDX-License-Identifier: GPL-2.0-only
static int qcom_battmgr_uke_status_read(struct qcom_battmgr *b,
		const struct qcom_battmgr_uke_observation *obs, u32 opcode,
		u32 property, u32 *value)
{
	struct qcom_battmgr_uke_transaction *tx = &b->transaction;
	int ret = qcom_battmgr_uke_observation_check(b, obs);

	assert(b->lock && uke_snapshot_valid(obs->kind, opcode, property));
	if (ret)
		return ret;
	*value = obs->kind == UKE_OBSERVE_PUMPS ? property : -property;
	if (++reads == inject) {
		switch (change) {
		case 1: tx->generation++; break;
		case 2: tx->source_generation++; break;
		case 3: tx->settings_generation++; break;
		case 4: tx->firmware_generation++; break;
		case 5: tx->instance_ns++; break;
		case 6: tx->suspended = true; break;
		case 7: tx->removing = true; break;
		case 8: tx->desynced = true; break;
		case 9: b->service_up = false; break;
		case 10: jiffies = obs->deadline; break;
		case 11: return -ENODATA;
		}
	}
	return 0;
}
