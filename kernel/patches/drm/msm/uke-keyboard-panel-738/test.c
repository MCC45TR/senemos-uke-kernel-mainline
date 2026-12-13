// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include "uke_panel_policy.h"

int main(void)
{
	int allowed = 0;

	for (int a = UKE_DESKTOP; a <= UKE_RETURNING; a++)
		for (int b = UKE_DESKTOP; b <= UKE_RETURNING; b++)
			for (int bits = 0; bits < 8; bits++) {
				bool dp = bits & 1, attached = bits & 2, forced = bits & 4;
				int err = uke_panel_transition(a, b, dp, attached, forced);
				if (err)
					continue;
				allowed++;
				assert(a != b);
				if (b == UKE_WITHDRAWN)
					assert(!forced && attached && dp && a == UKE_DESKTOP);
				if (b == UKE_OFFERED)
					assert(forced && !attached && dp && a == UKE_WITHDRAWN);
				if (b == UKE_RETURNING)
					assert(a == UKE_OFFERED);
				if (b == UKE_DESKTOP)
					assert(a == UKE_RETURNING || a == UKE_WITHDRAWN);
			}
	assert(allowed == 26);
	assert(uke_panel_transition(UKE_WITHDRAWN, UKE_OFFERED, true, true, true) == -EAGAIN);
	assert(uke_panel_transition(UKE_WITHDRAWN, UKE_OFFERED, false, false, true) == -ENOLINK);
	return 0;
}
