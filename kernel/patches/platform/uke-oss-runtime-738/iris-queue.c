// SPDX-License-Identifier: GPL-2.0-only
/* Run the production Iris queue and flush paths with in-memory ready lists. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
enum {
	DECODER, ENCODER, IRIS_INST_ERROR, V4L2_FIELD_ANY, V4L2_FIELD_NONE,
	V4L2_EVENT_EOS, VB2_BUF_STATE_ERROR, VB2_BUF_STATE_DONE,
};
enum vb2_buffer_state { FINISH = 99 };
#define IRIS_INST_SUB_DRC 1
#define IRIS_INST_SUB_DRC_LAST 2
#define IRIS_INST_SUB_DRAIN 4
#define IRIS_INST_SUB_DRAIN_LAST 8
#define V4L2_BUF_FLAG_LAST 1
#define V4L2_TYPE_IS_OUTPUT(t) ((t) == 0)
#define V4L2_TYPE_IS_CAPTURE(t) ((t) == 1)
struct v4l2_event { int type; };
struct vb2_queue { int type; struct iris_inst *inst; };
struct vb2_buffer {
	struct vb2_queue *vb2_queue;
	int type;
	struct { u32 bytesused; } planes[1];
};
struct vb2_v4l2_buffer {
	struct vb2_buffer vb2_buf;
	int field, flags, sequence, completed, result;
};
struct ready {
	struct vb2_v4l2_buffer *list[9];
	int count;
};
struct v4l2_m2m_ctx { struct ready q[2]; bool stopped; };
struct iris_inst {
	struct v4l2_m2m_ctx *m2m_ctx;
	int state, lock, sub_state, domain, sequence_cap, fh;
	bool last_buffer_dequeued;
};

#define mutex_lock(m) assert(++*(m) == 1)
#define mutex_unlock(m) assert(--*(m) == 0)
#define to_vb2_v4l2_buffer(v) ((struct vb2_v4l2_buffer *)(v))
#define vb2_get_drv_priv(q) ((q)->inst)
#define vb2_set_plane_payload(v, i, n) ((v)->planes[i].bytesused = (n))
#define v4l2_m2m_has_stopped(c) ((c)->stopped)
#define v4l2_m2m_mark_stopped(c) ((c)->stopped = true)
#define iris_inst_change_state(i, s) ((i)->state = (s))
#define v4l2_event_queue_fh(f, e) do { assert((e)->type == V4L2_EVENT_EOS); ++*(f); } while (0)
#define v4l2_m2m_src_buf_remove(c) take(&(c)->q[0], 0)
#define v4l2_m2m_dst_buf_remove(c) take(&(c)->q[1], 0)
#define v4l2_m2m_src_buf_remove_by_buf(c, b) take(&(c)->q[0], b)
#define v4l2_m2m_dst_buf_remove_by_buf(c, b) take(&(c)->q[1], b)
#define iris_vdec_qbuf(i, b) submit(i, b, DECODER)
#define iris_venc_qbuf(i, b) submit(i, b, ENCODER)

static int submitted, failure;

static void v4l2_m2m_buf_queue(struct v4l2_m2m_ctx *c, struct vb2_v4l2_buffer *b)
{
	struct ready *r = &c->q[b->vb2_buf.vb2_queue->type];

	assert(r->count < 9);
	r->list[r->count++] = b;
}

static struct vb2_v4l2_buffer *take(struct ready *r, struct vb2_v4l2_buffer *b)
{
	int i = 0;

	if (b)
		while (i < r->count && r->list[i] != b)
			i++;
	if (i == r->count) {
		assert(!b);
		return NULL;
	}
	b = r->list[i];
	r->count--;
	memmove(r->list + i, r->list + i + 1, (r->count - i) * sizeof(b));
	return b;
}

static int submit(struct iris_inst *inst, struct vb2_v4l2_buffer *b, int domain)
{
	struct ready *r = &inst->m2m_ctx->q[b->vb2_buf.type];

	assert(inst->lock && inst->domain == domain);
	/* Clock selection includes the active submission in the ready count. */
	assert(r->count > 0 && r->list[r->count - 1] == b);
	submitted++;
	return failure;
}

static void v4l2_m2m_buf_done(struct vb2_v4l2_buffer *b, int state)
{
	assert(!b->completed++);
	b->result = state;
}

#include "iris-queue-under-test.h"

static void run(int domain, int type, int ahead, int scenario)
{
	struct v4l2_m2m_ctx ctx = {};
	struct iris_inst inst = { .domain = domain, .m2m_ctx = &ctx };
	struct vb2_queue q[] = { { 0, &inst }, { 1, &inst } };
	struct vb2_v4l2_buffer prev[2][8] = {}, b = {};
	int old = ahead, expected;
	bool early = scenario > 3;

	for (int d = 0; d < 2; d++)
		for (int i = 0; i < old; i++) {
			prev[d][i].vb2_buf.vb2_queue = &q[d];
			v4l2_m2m_buf_queue(&ctx, &prev[d][i]);
		}
	b.vb2_buf.vb2_queue = &q[type];
	b.vb2_buf.type = type;
	b.vb2_buf.planes[0].bytesused = 4096;
	b.field = V4L2_FIELD_ANY;
	submitted = 0;
	failure = 0;
	switch (scenario) {
	case 1: failure = -EIO; break;
	case 2: failure = -ENOMEM; break;
	case 3: failure = -EBUSY; break;
	case 4: inst.state = IRIS_INST_ERROR; break;
	case 5:
		if (!type)
			b.vb2_buf.planes[0].bytesused = 0;
		else
			inst.sub_state = IRIS_INST_SUB_DRAIN | IRIS_INST_SUB_DRAIN_LAST;
		break;
	}
	iris_vb2_buf_queue(&b.vb2_buf);
	assert(!inst.lock && submitted == !early);
	expected = ahead + !scenario;
	if (ctx.q[type].count != expected)
		fprintf(stderr, "domain=%d type=%d error=%d ready=%d expected=%d done=%d\n",
			domain, type, failure, ctx.q[type].count, expected, b.completed);
	assert(ctx.q[type].count == expected && ctx.q[!type].count == ahead);
	assert(b.completed == !!scenario);
	if (scenario == 5 && type) {
		assert(b.result == VB2_BUF_STATE_DONE && inst.last_buffer_dequeued);
		assert(ctx.stopped && inst.fh == 1 && !b.vb2_buf.planes[0].bytesused);
	} else if (scenario) {
		assert(b.result == VB2_BUF_STATE_ERROR && inst.state == IRIS_INST_ERROR);
	}
	for (int d = 0; d < 2; d++) {
		for (int i = 0; i < old; i++)
			assert(ctx.q[d].list[i] == &prev[d][i]);
		iris_helper_buffers_done(&inst, d, FINISH);
		assert(!ctx.q[d].count);
		for (int i = 0; i < old; i++)
			assert(prev[d][i].completed == 1 && prev[d][i].result == FINISH);
	}
	assert(b.completed == 1);
}

int main(void)
{
	for (int i = 0; i < 2; i++)
		for (int j = 0; j < 2; j++)
			for (int ahead = 0; ahead <= 8; ahead++)
				for (int scenario = 0; scenario < 6; scenario++)
					run(i, j, ahead, scenario);
	puts("PASS Iris ready queue, single completion, EOS and flush in 216 cases");
	return 0;
}
