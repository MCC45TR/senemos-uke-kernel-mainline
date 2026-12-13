// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include "uke-camera-flicker-rust.h"

struct state {
	int start_error, shutter_error, starts, stops;
	u32 shutter[2];
};

static int start(void *context)
{
	struct state *s = context;

	if (s->start_error)
		return s->start_error;
	s->starts++;
	return 0;
}

static void stop(void *context)
{
	struct state *s = context;

	assert(s->starts == s->stops + 1);
	s->stops++;
}

static int shutter(void *context, u32 route, u32 optical_hz)
{
	struct state *s = context;

	assert(route < 2);
	if (s->shutter_error)
		return s->shutter_error;
	s->shutter[route] = optical_hz;
	return 0;
}

void check_flicker_callbacks(void)
{
	size_t bytes = uke_flicker_state_size();
	size_t align = uke_flicker_state_align();
	u8 scan[1024] = { 0 };
	void *p = aligned_alloc(align, bytes);
	struct state s = { 0 };
	struct uke_flicker_ops ops = { &s, start, stop, shutter };

	assert(p && bytes && align && !(bytes % align));
	assert(uke_flicker_init(p, bytes - 1, 0, 0, 0) == -EINVAL);
	assert(uke_flicker_init(p, bytes, 0, 0, 0) == 0);
	assert(uke_flicker_policy(p, &ops, 0, 3) == -EOPNOTSUPP);
	assert(!uke_flicker_policy(p, &ops, 0, 1));
	assert(!uke_flicker_policy(p, &ops, 1, 2));
	assert(!uke_flicker_stream(p, &ops, 0, 1));
	assert(!uke_flicker_stream(p, &ops, 1, 1));
	assert(s.shutter[0] == 100 && s.shutter[1] == 120 && !s.starts);
	assert(!uke_flicker_stream(p, &ops, 1, 0));
	assert(!uke_flicker_stream(p, &ops, 0, 0));
	free(p);

	p = aligned_alloc(align, bytes);
	assert(p && uke_flicker_init(p, bytes, 1000000, 500, 2000) == 1);
	assert(uke_flicker_policy(p, &ops, 2, 3) == -EINVAL);
	assert(uke_flicker_policy(p, &ops, 1, 4) == -EINVAL);
	assert(uke_flicker_stream(p, &ops, 1, 2) == -EINVAL);
	assert(uke_flicker_ingest(p, scan, sizeof(scan) - 1) == -EINVAL);
	assert(uke_flicker_ingest(p, NULL, sizeof(scan)) == -EINVAL);
	assert(uke_flicker_apply(p, NULL, 0) == -EINVAL);
	assert(!uke_flicker_policy(p, &ops, 0, 3));
	assert(!uke_flicker_policy(p, &ops, 1, 3));
	s.start_error = -EAGAIN;
	assert(uke_flicker_stream(p, &ops, 1, 1) == -EAGAIN);
	s.start_error = 0;
	s.shutter_error = 1;
	assert(uke_flicker_stream(p, &ops, 1, 1) == -EINVAL);
	assert(s.starts == 1 && s.stops == 1);
	s.shutter_error = 0;
	assert(!uke_flicker_stream(p, &ops, 1, 1));
	assert(!uke_flicker_stream(p, &ops, 0, 1));
	assert(s.starts == 2 && s.stops == 1);
	assert(!uke_flicker_discontinuity(p));
	assert(!uke_flicker_ingest(p, scan, sizeof(scan)));
	assert(!uke_flicker_apply(p, &ops, 1));
	assert(!uke_flicker_stream(p, &ops, 1, 0));
	assert(s.stops == 1);
	assert(!uke_flicker_stream(p, &ops, 0, 0));
	assert(s.stops == 2);
	free(p);
}
