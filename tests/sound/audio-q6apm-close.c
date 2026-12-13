/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

struct mutex { bool locked; };
struct kref { unsigned int refs; };
struct audioreach_graph;
struct idr { struct audioreach_graph *items[64]; };
struct q6apm {
	struct mutex cmd_lock, lock;
	struct idr graph_idr;
	void *dev;
};
struct audioreach_graph {
	struct kref refcount;
	struct q6apm *apm;
	int state;
	unsigned int id;
	void *graph;
};

#define APM_CMD_GRAPH_CLOSE 0x01001004
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define idr_for_each_entry(tree, graph, id) \
	for ((id) = 0; (id) < 64; (id)++) \
		if (((graph) = (tree)->items[id]))
#define dev_err(dev, format, ...) ((void)(dev))
#define UNIQUE_TOKEN_INNER(prefix, line) prefix##line
#define UNIQUE_TOKEN(prefix, line) UNIQUE_TOKEN_INNER(prefix, line)
#define guard(type) guard_##type
#define guard_mutex(ptr) \
	struct mutex *UNIQUE_TOKEN(lock_, __LINE__) __attribute__((cleanup(mutex_guard_exit))) \
		= mutex_lock(ptr)

static struct mutex *mutex_lock(struct mutex *lock)
{
	assert(!lock->locked);
	lock->locked = true;
	return lock;
}

static void mutex_unlock(struct mutex *lock)
{
	assert(lock->locked);
	lock->locked = false;
}

static void mutex_guard_exit(struct mutex **lock)
{
	mutex_unlock(*lock);
}

static struct audioreach_graph *idr_remove(struct idr *tree, unsigned int id)
{
	struct audioreach_graph *graph = tree->items[id];

	tree->items[id] = NULL;
	return graph;
}

static int expected_error, phase, frees;

static void q6apm_fs19xx_quiesce(struct audioreach_graph *graph)
{
	assert(graph->apm->cmd_lock.locked && phase++ == 0);
}

static int audioreach_graph_mgmt_cmd(struct audioreach_graph *graph, unsigned int opcode)
{
	assert(graph->apm->cmd_lock.locked && phase++ == 1);
	assert(opcode == APM_CMD_GRAPH_CLOSE);
	return expected_error;
}

static void q6apm_fs19xx_release(struct audioreach_graph *graph)
{
	assert(graph->apm->cmd_lock.locked && phase++ == 2);
	assert(graph->state == expected_error);
}

static void kfree(const void *ptr)
{
	assert(ptr);
	frees++;
}

#include "q6apm-close.inc"

int main(void)
{
	struct q6apm apm = {};
	struct audioreach_graph running = { .apm = &apm, .id = 1 };
	struct audioreach_graph closing = { .apm = &apm, .id = 40, .graph = &apm };
	const int results[] = { 0, -ETIMEDOUT, -EINVAL, -ENODEV };

	apm.graph_idr.items[running.id] = &running;
	for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
		expected_error = results[i];
		apm.graph_idr.items[closing.id] = &closing;
		phase = frees = 0;
		q6apm_put_audioreach_graph(&closing.refcount);
		assert(phase == 3);
		if (EXPECT_QUARANTINE && expected_error) {
			assert(apm.graph_idr.items[closing.id] == &closing);
			assert(!frees);
		} else {
			assert(!apm.graph_idr.items[closing.id]);
			assert(frees == 2);
		}
		assert(closing.state == expected_error);
		q6apm_purge_failed_graphs(&apm);
		assert(!apm.graph_idr.items[closing.id] && frees == 2);
		assert(apm.graph_idr.items[running.id] == &running);
		q6apm_purge_failed_graphs(&apm);
		assert(frees == 2);
	}
	puts("Q6APM CLOSE: amplifier gate, successful removal, failure ownership and final purge passed.");
	return 0;
}
