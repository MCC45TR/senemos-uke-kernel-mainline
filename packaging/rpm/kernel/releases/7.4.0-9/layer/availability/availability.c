// SPDX-License-Identifier: GPL-2.0-only
/* Reuse the port-wake transport fixture with the current driver extraction. */
#define main port_wake_main
#include "fixture.c"
#undef main

static void availability(void)
{
	static const u32 charge[] = { 18, 17 };
	unsigned int blocked = 0;

	uke_dual_gauge_304_observe = true;
	assert_features("1 global-3.0.304.0 0 1\n");
	for (unsigned int kind = 0; kind < ARRAY_SIZE(uke_snapshots); kind++) {
		if (!uke_snapshots[kind].dual)
			continue;
		run(kind, -EOPNOTSUPP, 0, "");
		blocked++;
	}
	assert(blocked == 5);
	assert_history(-EOPNOTSUPP, "");
	uke_dual_gauge_304_observe = false;
	assert_features("1 global-3.0.304.0 0 0\n");
	expected = charge;
	reply[18] = 8701000;
	reply[17] = 8850000;
	run(UKE_OBSERVE_CAPACITY, 0, 2, "9832\n");
	known = false;
	assert_features("1 unknown 0 0\n");
	run(UKE_OBSERVE_FG_EXTREMA, -EOPNOTSUPP, 0, "");
	run(UKE_OBSERVE_CAPACITY, 0, 2, "9832\n");
	known = true;
	provider = false;
	assert_features("1 unavailable 0 0\n");
	run(UKE_OBSERVE_FG_EXTREMA, -EOPNOTSUPP, 0, "");
	provider = true;
	privileged = false;
	run(UKE_OBSERVE_FG_EXTREMA, -EACCES, 0, "");
	privileged = true;
	puts("PASS five paired series and history blocked without GET, pack preserved");
}

static void extrema(void)
{
	static const u32 ids[] = { 188, 189, 198, 200, 201, 205, 206, 207 };
	const int kind = UKE_OBSERVE_FG_EXTREMA;
	unsigned int failed = 0;

	expected = ids;
	assert(uke_snapshots[kind].count == ARRAY_SIZE(ids));
	for (u32 p = 0; p < ARRAY_SIZE(reply); p++) {
		bool allowed = false;

		for (unsigned int i = 0; i < ARRAY_SIZE(ids); i++)
			allowed |= p == ids[i];
		assert(uke_snapshot_valid(kind, 0x50, p) == allowed);
		assert(!uke_snapshot_valid(kind, 0x51, p));
		assert(!uke_snapshot_valid(kind, 0x30, p));
	}
	reply[188] = -9;
	reply[198] = -3;
	reply[200] = 12;
	reply[206] = 41;
	run(kind, 0, 8, PREFIX "-9 na -3 12 0 na 41 0\n");
	run(UKE_OBSERVE_FG_STRESS, -ENODATA, 2, "");
	expected = ids + 5;
	run(UKE_OBSERVE_FG_LIFETIME, -ENODATA, 1, "");
	expected = ids;
	reply[189] = 4500;
	reply[205] = 4501;
	run(kind, 0, 8, PREFIX "-9 4500 -3 12 0 4501 41 0\n");
	reply[188] = INT_MIN;
	reply[189] = -1;
	reply[200] = INT_MAX;
	reply[207] = -2;
	run(kind, 0, 8, PREFIX "na na -3 na 0 4501 41 na\n");
	for (fault = 1; fault <= ARRAY_SIZE(ids); fault++) {
		for (inject = TRANSPORT; inject <= REBOOT; inject++) {
			int err = inject == TIMEOUT ? -ETIMEDOUT : inject == SIGNAL ? -EINTR :
				  inject == TRANSPORT ? -EIO : inject == UNCERTAIN ? -EPIPE : -EAGAIN;

			run(kind, err, fault, "");
			failed++;
		}
	}
	assert(!history.count);
	printf("PASS sparse extrema, strict legacy formats, %u interrupted series\n", failed);
}

int main(void)
{
	availability();
	extrema();
	return 0;
}
