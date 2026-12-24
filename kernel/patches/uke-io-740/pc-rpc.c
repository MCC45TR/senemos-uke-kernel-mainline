// SPDX-License-Identifier: GPL-2.0-only
/* Replay interrupted calls with mock queues and reference counts. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdatomic.h>
typedef uint32_t u32;
struct queue { struct queue *next, *prev; };
struct fastrpc_user { bool lock; struct queue pending, interrupted; };
struct fastrpc_invoke_ctx {
	struct fastrpc_user *fl;
	struct queue node;
	u32 pid, handle, sc;
	unsigned int refcount, put_work;
	atomic_int put_work_scheduled;
};
static struct task { u32 pid; } process, *current = &process;
#define atomic_xchg atomic_exchange
static void schedule_work(unsigned *work) { ++*work; }
static void spin_lock(bool *l) { assert(!*l); *l = true; }
static void spin_unlock(bool *l) { assert(*l); *l = false; }
static bool kref_get_unless_zero(unsigned *n)
{
	if (!*n)
		return false;
	++*n;
	return true;
}
static void fastrpc_context_put(struct fastrpc_invoke_ctx *ctx)
{
	assert(ctx->refcount && !ctx->fl->lock);
	--ctx->refcount;
}
static void init(struct queue *q) { q->next = q->prev = q; }
static void list_move_tail(struct queue *item, struct queue *q)
{
	item->prev->next = item->next;
	item->next->prev = item->prev;
	item->prev = q->prev;
	item->next = q;
	q->prev->next = item;
	q->prev = item;
}
#define list_for_each_entry(pos, head, fld) \
	for (struct queue *it = (head)->next; it != (head) && \
		((pos) = (void *)((char *)it - offsetof(struct fastrpc_invoke_ctx, fld)), 1); \
		it = it->next)
#include "rpc.inc"

int main(void)
{
	struct fastrpc_user user = { 0 };
	struct fastrpc_invoke_ctx a = { .fl = &user, .pid = 7, .handle = 8, .sc = 9,
					.refcount = 2 };
	struct fastrpc_invoke_ctx b = { .fl = &user, .pid = 7, .handle = 10, .sc = 9,
					.refcount = 1 };

	init(&user.interrupted);
	init(&user.pending);
	init(&a.node);
	init(&b.node);
	list_move_tail(&a.node, &user.pending);
	list_move_tail(&b.node, &user.pending);
	fastrpc_context_save_interrupted(&a);
	fastrpc_context_save_interrupted(&b);
	assert(user.pending.next == &user.pending);
	current->pid = 1;
	assert(!fastrpc_context_restore_interrupted(&user, 8, 9));
	current->pid = 7;
	assert(!fastrpc_context_restore_interrupted(&user, 12, 9));
	assert(!fastrpc_context_restore_interrupted(&user, 8, 4));
	assert(fastrpc_context_restore_interrupted(&user, 10, 9) == &b);
	assert(b.refcount == 1 && user.pending.next == &b.node);
	assert(!fastrpc_context_restore_interrupted(&user, 10, 9));
	assert(fastrpc_context_restore_interrupted(&user, 8, 9) == &a);
	assert(a.refcount == 2 && user.pending.prev == &a.node);
	fastrpc_context_save_interrupted(&a);
	a.refcount = 0;
	assert(!fastrpc_context_restore_interrupted(&user, 8, 9));
	assert(!a.refcount && !user.lock && user.interrupted.next == &a.node);
	for (int i = 0; i < 32; ++i)
		fastrpc_context_schedule_put_work(&b);
	assert(b.put_work == 1);
	puts("PASS FastRPC call matching, queue transitions, zero ref and single release");
}
