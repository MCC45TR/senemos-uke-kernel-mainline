// SPDX-License-Identifier: GPL-2.0-only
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
			assert(!uke_snapshot_valid(kind, 0x51, i));
			assert(!uke_snapshot_valid(UKE_OBSERVE_MIFC, 0x50, i));
		}
		for (inject = 1; inject <= count; inject++)
		for (change = 0; change <= 15; change++) {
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
				assert(!buf[0] && ret < 0 && reads == (change >= 12 ? 0 : inject));
				if (change == 10)
					assert(ret == -ETIMEDOUT);
			}
			cases++;
		}
	}
	printf("Pump and FG1: %u cases and 6144 property checks passed\n", cases);
}
