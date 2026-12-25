// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "floor-under-test.h"

int main(void)
{
	unsigned int hz, refresh;

	for (refresh = 30; refresh <= 144; refresh++) {
		for (hz = 0; hz <= 145; hz++) {
			int accepted = hz >= 30 && hz < refresh;
			assert(uke_floor_validate(30, 31, hz, refresh - 1) == -EAGAIN);
			assert(uke_floor_validate(30, 30, hz, refresh - 1) ==
				(accepted ? 0 : -ERANGE));
			assert(uke_floor_for_mode(hz, 30, refresh) ==
				(accepted ? hz : 30));
		}
	}
	assert(uke_floor_for_mode(120, 0, 90) == 0);
	assert(uke_floor_validate(30, 30, 144, 240) == -ERANGE);
	puts("VRR floor range, stale requests and mode fallback passed");
	return 0;
}
