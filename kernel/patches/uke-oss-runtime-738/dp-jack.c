// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the real DRM notifications with no device, clock or PCM access. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define READ_ONCE(x) (x)
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define HZ 250
#define DRM_ERROR(msg) (++errors)

struct jack {
	bool connected;
	unsigned int calls;
};
struct msm_dp {
	struct jack *connector;
	bool audio_enabled;
};
struct msm_dp_display_private {
	struct msm_dp msm_dp_display;
	bool audio_supported;
	bool plugged;
	bool audio_comp;
};
static unsigned int waits, errors;

static void drm_connector_hdmi_audio_plugged_notify(struct jack *jack, bool on)
{
	jack->connected = on;
	jack->calls++;
}

static bool wait_for_completion_timeout(bool *comp, unsigned int timeout)
{
	struct msm_dp_display_private *dp =
		container_of(comp, struct msm_dp_display_private, audio_comp);

	assert(dp->msm_dp_display.audio_enabled);
	assert(!dp->msm_dp_display.connector->connected);
	assert(timeout == 5 * HZ);
	waits++;
	return *comp;
}

#include "dp-jack-under-test.h"

int main(void)
{
	for (unsigned int i = 0; i < 16; i++) {
		struct jack jack = { 0 };
		struct msm_dp_display_private dp = {
			.msm_dp_display.connector = &jack,
			.audio_supported = i & 1,
			.plugged = true,
			.audio_comp = i & 8,
		};
		bool started = dp.audio_supported && (i & 2);
		bool unplug = i & 4;

		waits = errors = 0;
		msm_dp_display_handle_plugged_change(&dp.msm_dp_display, true);
		assert(jack.connected == dp.audio_supported);
		dp.msm_dp_display.audio_enabled = started;
		if (unplug) {
			msm_dp_display_handle_plugged_change(&dp.msm_dp_display, false);
			dp.plugged = false;
		}
		unsigned int before = jack.calls;

		msm_dp_display_audio_notify_disable(&dp);
		assert(!jack.connected);
		assert(!dp.msm_dp_display.audio_enabled);
		assert(waits == started);
		assert(errors == (started && !dp.audio_comp));
		if (!dp.audio_supported || (unplug && !started))
			assert(jack.calls == before);
		else
			assert(jack.calls == before + 1);

		if (!unplug && dp.audio_supported) {
			msm_dp_display_handle_plugged_change(&dp.msm_dp_display, true);
			assert(jack.connected);
			msm_dp_display_audio_notify_disable(&dp);
			assert(!jack.connected && waits == started);
		}
	}
	puts("DP audio jack, shutdown ordering and resume: 16 cases passed");
}
