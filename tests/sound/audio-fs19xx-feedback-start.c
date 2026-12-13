/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint32_t u32;
struct audioreach_sub_graph { u32 sub_graph_id; };
struct sub_graph_list {
	const struct audioreach_sub_graph *items;
	int count;
};
struct audioreach_graph_info {
	int num_sub_graphs;
	struct sub_graph_list sg_list;
};
struct q6apm { int unused; };
struct audioreach_graph {
	struct audioreach_graph_info *info;
	struct q6apm *apm;
	unsigned int start_count;
};
struct q6apm_graph {
	struct audioreach_graph *ar_graph;
	bool protected;
};
struct apm_module_param_data {
	u32 module_instance_id;
	u32 param_id;
	u32 param_size;
	u32 error_code;
};
struct apm_graph_mgmt_cmd {
	struct apm_module_param_data param_data;
	u32 num_sub_graphs;
	u32 sub_graph_id_list[];
};
struct gpr_pkt { u32 opcode; };
struct send_event {
	u32 opcode;
	int count;
	u32 ids[4];
};

#define GPR_HDR_SIZE 24
#define APM_CMD_HDR_SIZE 16
#define APM_MODULE_PARAM_DATA_SIZE 16
#define APM_MODULE_INSTANCE_ID 1
#define APM_PARAM_ID_SUB_GRAPH_LIST 0x08001005
#define APM_CMD_GRAPH_START 0x01001002
#define APM_CMD_GRAPH_STOP 0x01001003
#define APM_GRAPH_MGMT_PSIZE(cmd, n) (sizeof(*(cmd)) + sizeof(u32) * (n))
#define IS_ERR(pkt) (!(pkt))
#define PTR_ERR(pkt) (-ENOMEM)
#define EXPORT_SYMBOL_GPL(name)
#define __free(name) __attribute__((cleanup(free_packet)))
#define list_for_each_entry(entry, head, member)				    \
	for (int pos = 0; pos < (head)->count &&				    \
	     ((entry) = (struct audioreach_sub_graph *)&(head)->items[pos]);   \
	     ++pos)

static struct send_event observed[4];
static int sent, fail_send, opened, faulted, guard_error;

static void free_packet(struct gpr_pkt **pkt)
{
	free(*pkt);
}

static struct gpr_pkt *audioreach_alloc_apm_cmd_pkt(int size, u32 opcode, int port)
{
	struct gpr_pkt *pkt;

	assert(port == 0 && size >= 24 && size <= 36);
	pkt = calloc(1, GPR_HDR_SIZE + APM_CMD_HDR_SIZE + size);
	assert(pkt);
	pkt->opcode = opcode;
	return pkt;
}

static int q6apm_send_cmd_sync(struct q6apm *apm, struct gpr_pkt *pkt, int port)
{
	const struct apm_graph_mgmt_cmd *cmd =
		(void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	struct send_event *event;

	assert(apm && port == 0);
	assert(sent < 4);
	assert(cmd->num_sub_graphs >= 1 && cmd->num_sub_graphs <= 4);
	assert(cmd->param_data.module_instance_id == APM_MODULE_INSTANCE_ID);
	assert(cmd->param_data.param_id == APM_PARAM_ID_SUB_GRAPH_LIST);
	assert(cmd->param_data.param_size == sizeof(u32) * (cmd->num_sub_graphs + 1));
	assert(cmd->param_data.error_code == 0);
	if (pkt->opcode == APM_CMD_GRAPH_STOP)
		assert(faulted == 1);
	event = &observed[sent++];
	event->opcode = pkt->opcode;
	event->count = cmd->num_sub_graphs;
	for (int i = 0; i < event->count; ++i)
		event->ids[i] = cmd->sub_graph_id_list[i];

	return sent == fail_send ? -ETIMEDOUT : 0;
}

static bool q6apm_fs19xx_graph(const struct q6apm_graph *graph)
{
	return graph->protected;
}

static int q6apm_fs19xx_started(const struct q6apm_graph *graph)
{
	if (graph->protected) {
		assert(sent == 2);
		if (!guard_error)
			++opened;
	}
	return guard_error;
}

static void q6apm_fs19xx_stopped(const struct q6apm_graph *graph, bool failed)
{
	assert(graph->protected && failed);
	++faulted;
}

#include "feedback-start.inc"

static void reset(struct q6apm_graph *graph, const struct audioreach_sub_graph *items,
		  int count)
{
	*graph->ar_graph->info = (struct audioreach_graph_info){
		.num_sub_graphs = count,
		.sg_list = { .items = items, .count = count },
	};
	graph->ar_graph->start_count = 0;
	sent = fail_send = opened = faulted = guard_error = 0;
}

int main(void)
{
	static const struct audioreach_sub_graph fitted[] = {
		{ 0x4005 }, { 0x4012 }, { 0x4013 },
	};
	static const struct audioreach_sub_graph duplicate[] = {
		{ 0x4013 }, { 0x4013 }, { 0x4012 },
	};
	struct audioreach_graph_info info;
	struct q6apm apm;
	struct audioreach_graph reachable = { .info = &info, .apm = &apm };
	struct q6apm_graph graph = { .ar_graph = &reachable };

	reset(&graph, fitted, 3);
	assert(q6apm_graph_start(&graph) == 0);
	assert(sent == 1 && observed[0].count == 3 && observed[0].ids[2] == 0x4013);
	assert(!opened && !faulted && reachable.start_count == 1);

	graph.protected = true;
	reset(&graph, fitted, 3);
	assert(q6apm_graph_start(&graph) == 0);
	assert(sent == 2 && opened == 1 && !faulted);
	assert(observed[0].opcode == APM_CMD_GRAPH_START && observed[0].count == 1);
	assert(observed[0].ids[0] == 0x4013);
	assert(observed[1].opcode == APM_CMD_GRAPH_START && observed[1].count == 2);
	assert(observed[1].ids[0] == 0x4005 && observed[1].ids[1] == 0x4012);
	assert(q6apm_graph_start(&graph) == 0);
	assert(sent == 2 && reachable.start_count == 2);

	for (int failure = 1; failure <= 2; ++failure) {
		reset(&graph, fitted, 3);
		fail_send = failure;
		assert(q6apm_graph_start(&graph) == -ETIMEDOUT);
		assert(sent == failure + 1 && faulted == 1 && !opened && !reachable.start_count);
		assert(observed[failure].opcode == APM_CMD_GRAPH_STOP);
		assert(observed[failure].count == 3 && observed[failure].ids[2] == 0x4013);
	}

	reset(&graph, fitted, 3);
	guard_error = -EACCES;
	assert(q6apm_graph_start(&graph) == -EACCES);
	assert(sent == 3 && faulted == 1 && !opened && !reachable.start_count);
	assert(observed[2].opcode == APM_CMD_GRAPH_STOP);

	reset(&graph, fitted, 2);
	assert(q6apm_graph_start(&graph) == -EINVAL);
	assert(sent == 1 && faulted == 1 && observed[0].opcode == APM_CMD_GRAPH_STOP);

	reset(&graph, duplicate, 3);
	assert(q6apm_graph_start(&graph) == -EINVAL);
	assert(sent == 1 && faulted == 1 && observed[0].opcode == APM_CMD_GRAPH_STOP);

	puts("Feedback START: exact subgraph lists, acknowledged order, faults, and ordinary graphs passed.");
}
