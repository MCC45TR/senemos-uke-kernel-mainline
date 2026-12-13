// SPDX-License-Identifier: GPL-2.0-only
static void check_request(enum qcom_battmgr_uke_observation_kind kind, u32 property,
			  bool allowed)
{
	struct qcom_battmgr_property_request r = {
		.hdr = { PMIC_GLINK_OWNER_BATTMGR, PMIC_GLINK_REQ_RESP, 0x50 },
		.property = property,
	};

	assert(sizeof(r) == 24);
	assert(qcom_battmgr_uke_observation_request_valid(&r, sizeof(r), kind) == allowed);
	assert(!qcom_battmgr_uke_observation_request_valid(&r, sizeof(r) - 1, kind));
	assert(!qcom_battmgr_uke_observation_request_valid(&r, sizeof(r) + 1, kind));
	enabled = false;
	assert(!qcom_battmgr_uke_observation_request_valid(&r, sizeof(r), kind));
	enabled = true;
	for (int i = 0; i < 5; i++) {
		struct qcom_battmgr_property_request bad = r;

		switch (i) {
		case 0: bad.battery++; break;
		case 1: bad.value++; break;
		case 2: bad.hdr.owner++; break;
		case 3: bad.hdr.type++; break;
		case 4: bad.hdr.opcode++; break;
		}
		assert(!qcom_battmgr_uke_observation_request_valid(&bad, sizeof(bad), kind));
	}
}

int main(void)
{
	struct device dev;
	char buf[4096];
	unsigned cases = 0;
	for (int group = 0; group < 2; group++) {
		enum qcom_battmgr_uke_observation_kind kind =
			group ? UKE_OBSERVE_FG1 : UKE_OBSERVE_PUMPS;
		int count = group ? 4 : 6;
		for (unsigned i = 0; i < 1024; i++) {
			bool allowed = group ? ((i >= 181 && i <= 183) || i == 194) :
					       ((i >= 35 && i <= 39) || i == 41);
			assert(uke_snapshot_valid(kind, 0x50, i) == allowed);
			check_request(kind, i, allowed);
			assert(!uke_snapshot_valid(kind, 0x51, i));
			assert(!uke_snapshot_valid(UKE_OBSERVE_MIFC, 0x50, i));
		}
		for (inject = 1; inject <= count; inject++)
		for (change = 0; change <= 17; change++) {
			jiffies = ~0UL - HZ;
			admin = change != 12;
			interrupted = change == 13;
			dev.mgr = (struct qcom_battmgr) {
				.variant = change == 14 ? 0 : QCOM_BATTMGR_UKE,
				.service_up = true, .lock = change == 15,
				.transaction = { 1, 2, 3, 4, 5 },
			};
			buf[0] = 0;
			reads = 0;
			int ret = uke_snapshot_show(&dev, buf, kind);

			assert(dev.mgr.lock == (change == 15));
			if (!change) {
				assert(ret == (int)strlen(buf) && reads == count);
				assert(!strcmp(buf, group ? "1 1 2 3 4 -181 -182 -183 -194\n" :
							    "1 1 2 3 4 35 36 37 38 39 41\n"));
			} else {
				int expected_reads = change >= 12 && change <= 15 ? 0 : inject;

				if (change == 16)
					expected_reads--;
				assert(!buf[0] && ret < 0 && reads == expected_reads);
				if (change >= 16 || change == 13)
					assert(ret == -EINTR);
				if (change == 10)
					assert(ret == -ETIMEDOUT);
			}
			cases++;
		}
	}
	printf("Pump and FG1: %u cases, 6144 property and 18432 request checks passed\n", cases);
}
