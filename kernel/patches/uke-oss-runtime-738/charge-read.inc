// SPDX-License-Identifier: GPL-2.0-only
static u32 qcom_battmgr_uke_generation(struct qcom_battmgr *b)
{
	assert(0);
	return 0;
}

static int qcom_battmgr_request(struct qcom_battmgr *b, void *request, size_t len)
{
	assert(0);
	return -EINVAL;
}

static int qcom_battmgr_uke_request(struct qcom_battmgr *b,
		const struct qcom_battmgr_property_request *request, size_t len, bool fcc,
		const struct qcom_battmgr_uke_observation *obs)
{
	struct qcom_battmgr_uke_transaction *tx = &b->transaction;
	struct qcom_battmgr_uke_observation_send send = { b, obs };
	int ret;

	assert(b->lock && !fcc && obs);
	assert(qcom_battmgr_uke_observation_request_valid(request, len, obs->kind));
	if (change == 16 && reads + 1 == inject)
		interrupted = true;
	ret = qcom_battmgr_uke_observation_validate_send(&send);
	if (ret)
		return ret;
	tx->response.intval.value = obs->kind == UKE_OBSERVE_PUMPS ?
		request->property : -request->property;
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
		case 17: interrupted = true; break;
		}
	}
	return 0;
}
