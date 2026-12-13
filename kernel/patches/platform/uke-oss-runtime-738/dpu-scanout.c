// SPDX-License-Identifier: GPL-2.0-only
/* Host test of the DPU scanout callback used for DRM vblank timestamps. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef int64_t ktime_t;

struct drm_crtc {
	unsigned int index;
};

struct drm_encoder {
	int line;
};

struct drm_display_mode {
	int crtc_vdisplay, crtc_vsync_start, crtc_vsync_end, crtc_vtotal;
};

static struct drm_encoder encoder;
static bool attached = true;
static unsigned int errors, reads, ticks;

static struct drm_encoder *get_encoder_from_crtc(struct drm_crtc *crtc)
{
	assert(crtc->index < 2);
	return attached ? &encoder : NULL;
}

static int dpu_encoder_get_linecount(struct drm_encoder *enc)
{
	assert(enc == &encoder);
	reads++;
	return enc->line;
}

static ktime_t ktime_get(void)
{
	return ++ticks;
}

#define DRM_ERROR(fmt, pipe) do { assert((pipe) < 2); errors++; } while (0)

#include "scanout-under-test.h"

static void sweep(struct drm_display_mode mode, unsigned int index)
{
	struct drm_crtc crtc = { .index = index };
	int line, active = 0, blank = 0;
	int height = mode.crtc_vdisplay;
	int total = mode.crtc_vtotal;

	for (line = 1; line <= total; line++) {
		/* Rotate the counter into modeline order, starting at active row 0. */
		int row = (line - 1 + mode.crtc_vsync_start) % total;
		int want = row < height ? row : row - total;
		int v = INT_MIN, h = INT_MIN;
		ktime_t start = 0, end = 0;
		unsigned int before = reads;

		encoder.line = line;
		assert(dpu_crtc_get_scanout_position(&crtc, true, &v, &h,
						     &start, &end, &mode));
		assert(reads == before + 1 && start > 0 && end == start + 1);
		if (v != want)
			fprintf(stderr, "height %d total %d line %d: got %d, expected %d\n",
				height, total, line, v, want);
		assert(v == want && h == 0);
		if (v < 0)
			blank++;
		else
			active++;
		before = ticks;
		assert(dpu_crtc_get_scanout_position(&crtc, false, &v, &h,
						     NULL, NULL, &mode));
		assert(v == want && !h && before == ticks);
	}
	assert(active == height && blank == total - height);
}

static void unavailable(void)
{
	const struct drm_display_mode mode = { 2136, 2162, 2164, 2310 };
	const int invalid[] = { -EINVAL, INT_MIN, 0, 2311, INT_MAX };
	struct drm_crtc crtc = { .index = 0 };
	int v = 7, h = 11;
	ktime_t st = 0, et = 0;
	unsigned int i, before;

	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		encoder.line = invalid[i];
		before = reads;
		assert(!dpu_crtc_get_scanout_position(&crtc, true, &v, &h,
						      &st, &et, &mode));
		assert(reads == before + 1 && et == st + 1);
		assert(v == 7 && h == 11);
	}
	attached = false;
	before = reads;
	assert(!dpu_crtc_get_scanout_position(&crtc, false, &v, &h,
					      NULL, NULL, &mode));
	assert(errors == 1 && reads == before && v == 7 && h == 11);
}

int main(void)
{
	int start;

	sweep((struct drm_display_mode){ 2136, 2162, 2164, 2310 }, 0);
	sweep((struct drm_display_mode){ 2136, 4472, 4474, 4620 }, 0);
	sweep((struct drm_display_mode){ 2160, 2168, 2178, 2250 }, 1);
	/* Cover all front porch lengths with room for sync and back porch. */
	for (start = 2160; start <= 2220; start++)
		sweep((struct drm_display_mode){ 2160, start, start + 1, 2222 }, 1);
	unavailable();
	printf("DPU scanout validated %u counter reads\n", reads);
	return 0;
}
