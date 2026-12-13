// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <linux/types.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
struct csid_device { void *base; u32 id; };
struct v4l2_fh { void *vdev; };
struct v4l2_event { u32 type; union { unsigned char data[64]; } u; };
struct v4l2_subscribed_event { struct v4l2_fh *fh; };
struct v4l2_event_subscription { u32 type, id, flags; };
struct v4l2_subscribed_event_ops {
	int (*add)(struct v4l2_subscribed_event *, unsigned int);
	void (*del)(struct v4l2_subscribed_event *);
};
struct camss_buffer {
	struct { struct { u64 timestamp; u32 index; } vb2_buf; u32 sequence; } vb;
};
struct camss_video { struct { void *owner; } vb2_q; bool ipp_timing; };
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define video_get_drvdata(v) (v)
#define TK_OFFS_BOOT 1
#define ktime_mono_to_any(t, clock) ((t) + 123)
static u32 regs[256], reads[256], mutate, events;
static struct v4l2_event last;
static u32 sequence = 42;
static struct v4l2_fh *recipient;
static u32 readl(const void *addr)
{
	unsigned int index = (const u32 *)addr - regs;

	assert(index < 256);
	return regs[index] + (++reads[index] == 2 && index * 4 == mutate);
}
static void v4l2_event_queue_fh(struct v4l2_fh *fh, const struct v4l2_event *ev)
{
	last = *ev;
	recipient = fh;
	events++;
}
static int v4l2_event_subscribe(struct v4l2_fh *fh, const struct v4l2_event_subscription *sub,
				unsigned int count, const struct v4l2_subscribed_event_ops *ops)
{
	struct v4l2_subscribed_event sev = { fh };

	assert(count == 16 && ops && ops->add && ops->del);
	return ops->add(&sev, count);
}
#include "ipp-under-test.h"

static struct camss_ipp_timing run(struct camss_video *v, u32 csid, u32 start, u32 old,
				    u32 end, u32 prev, u32 change)
{
	struct csid_device rx = { regs, csid };
	struct camss_buffer buf = { .vb = { { 10000000001ULL, 5 }, sequence++ } };
	struct camss_ipp_timing timing;

	memset(reads, 0, sizeof(reads));
	regs[CSID_860_IPP_SOF_CURRENT / 4] = start;
	regs[CSID_860_IPP_SOF_PREVIOUS / 4] = old;
	regs[CSID_860_IPP_EOF_CURRENT / 4] = end;
	regs[CSID_860_IPP_EOF_PREVIOUS / 4] = prev;
	mutate = change;
	events = 0;
	camss_video_ipp_done(v, &rx, &buf);
	if (!events) {
		for (int i = 0; i < 256; i++)
			assert(!reads[i]);
		return (struct camss_ipp_timing){};
	}
	assert(events == 1 && recipient == v->vb2_q.owner);
	assert(last.type == V4L2_EVENT_CAMSS_IPP_TIMING);
	memcpy(&timing, last.u.data, sizeof(timing));
	assert(timing.index == 5 && timing.sequence == sequence - 1 && timing.csid == csid);
	assert(timing.completion_ns == 10000000001ULL && timing.completion_boot_ns == 10000000124ULL);
	assert(!timing.reserved[0] && !timing.reserved[1]);
	if (!timing.flags)
		assert(!timing.sof_ticks && !timing.eof_ticks && !timing.previous_eof_ticks);
	return timing;
}

int main(void)
{
	struct camss_video v = {};
	struct camss_pix_fh pix = { .fh.vdev = &v }, other = { .fh.vdev = &v };
	struct v4l2_subscribed_event sev = { &pix.fh };
	struct v4l2_event_subscription sub = { .type = V4L2_EVENT_CAMSS_IPP_TIMING };
	struct camss_ipp_timing t;

	assert(camss_video_subscribe(&pix.fh, &sub) == -EINVAL);
	v.ipp_timing = true;
	sub.flags = 1;
	assert(camss_video_subscribe(&pix.fh, &sub) == -EINVAL);
	sub.flags = 0;
	sub.id = 1;
	assert(camss_video_subscribe(&pix.fh, &sub) == -EINVAL);
	sub.id = 0;
	sub.type++;
	assert(camss_video_subscribe(&pix.fh, &sub) == -EINVAL);
	sub.type--;
	assert(!camss_video_subscribe(&pix.fh, &sub));
	run(&v, 0, 120, 20, 180, 80, 0);
	assert(!events);
	v.vb2_q.owner = &other.fh;
	run(&v, 0, 120, 20, 180, 80, 0);
	assert(!events);
	v.vb2_q.owner = &pix.fh;
	for (u32 id = 0; id < 2; id++) {
		t = run(&v, id, 120, 20, 180, 80, 0);
		assert(t.flags == 1 && t.sof_ticks == 120 && t.eof_ticks == 180 && t.previous_eof_ticks == 80);
		/* An EOF can still be latched for the next buffer. */
		assert(!run(&v, id, 220, 120, 180, 80, 0).flags);
		assert(!run(&v, id, 120, 20, 180, 80, 0).flags);
		assert(!run(&v, id, 110, 10, 170, 70, 0).flags);
		t = run(&v, id, 220, 120, 280, 180, 0);
		assert(t.flags == 1 && t.sof_ticks == 220);
		/* Skip the discontinuity, then accept the next adjacent interval. */
		assert(!run(&v, id, 420, 320, 480, 380, 0).flags);
		assert(!run(&v, id, 520, 420, 480, 380, 0).flags);
		assert(run(&v, id, 620, 520, 580, 480, 0).flags == 3);
		/* STREAMON can restart the sequence on the same file handle. */
		sequence = 0;
		t = run(&v, id, 220, 120, 180, 80, 0);
		assert(t.flags == 3 && t.sof_ticks == 120);
		sequence = 0;
		for (u32 reg = 0x398; reg <= 0x3b0; reg += 8)
			assert(!run(&v, id, 220, 120, 180, 80, reg).flags);
		assert(!run(&v, id, 120, 100, 180, 80, 0).flags);
		assert(!run(&v, id, 220, 20, 180, 80, 0).flags);
		assert(!run(&v, id, 120, 20, 180, 0, 0).flags);
		assert(!run(&v, id, 180, 20, 180, 80, 0).flags);
		assert(!run(&v, id, 120, 20, 80, 80, 0).flags);
	}
	camss_timing_del(&sev);
	run(&v, 0, 120, 20, 180, 80, 0);
	assert(!events);
	puts("IPP timing: owner, two receivers, delayed DMA, invalid latches and idle checks passed");
}
