/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;

#define UKE_FS19XX_CAPTURE_SG_ID 0x4014
#define APM_CMD_GRAPH_PREPARE 0x01001001
#define APM_CMD_GRAPH_START 0x01001002
#define APM_CMD_GRAPH_STOP 0x01001003
#define APM_CMD_GRAPH_CLOSE 0x01001004
#define APM_CMD_GRAPH_FLUSH 0x01001005
#define APM_MODULE_INSTANCE_ID 1
#define APM_PARAM_ID_SUB_GRAPH_LIST 0x08001005
#define GPR_HDR_SIZE 24
#define APM_CMD_HDR_SIZE 16

struct apm_module_param_data {
	u32 module_instance_id, param_id, param_size, error_code;
};
#define APM_MODULE_PARAM_DATA_SIZE sizeof(struct apm_module_param_data)
struct apm_graph_mgmt_cmd {
	struct apm_module_param_data param_data;
	u32 num_sub_graphs;
	u32 sub_graph_id_list[];
};
#define APM_GRAPH_MGMT_PSIZE(ptr, count) ((sizeof(*(ptr)) + 4 * (count) + 7) & ~7)

struct list { void *first, *next; };
#define list_for_each_entry(element, head, member) \
	for (element = (head)->first; element; element = element->member.next)

struct audioreach_sub_graph { struct list node; u32 sub_graph_id; };
struct audioreach_graph_info { struct list sg_list; u32 num_sub_graphs; };
struct q6apm { int unused; };
struct audioreach_graph {
	struct audioreach_graph_info *info;
	struct q6apm *apm;
	bool uke_vi_capture;
};

struct gpr_pkt { _Alignas(u32) uint8_t wire[96]; };
#define __free(arg)
#define IS_ERR(value) false
#define PTR_ERR(value) (-ENOMEM)

static struct gpr_pkt pkt;
static u32 command, expected;
static unsigned int payload, sends;

static struct gpr_pkt *audioreach_alloc_apm_cmd_pkt(int size, u32 opcode, u32 token)
{
	assert(size > 0 && size + GPR_HDR_SIZE + APM_CMD_HDR_SIZE < (int)sizeof(pkt.wire));
	assert(!token);
	command = opcode;
	payload = size;
	memset(&pkt, 0, sizeof(pkt));
	return &pkt;
}

static int q6apm_send_cmd_sync(struct q6apm *apm, const struct gpr_pkt *msg, u32 response)
{
	const struct apm_graph_mgmt_cmd *body = (const void *)(msg->wire + GPR_HDR_SIZE + APM_CMD_HDR_SIZE);
	u32 seen = 0;

	assert(apm && msg == &pkt && !response);
	assert(command == expected);
	assert(body->param_data.module_instance_id == APM_MODULE_INSTANCE_ID);
	assert(body->param_data.param_id == APM_PARAM_ID_SUB_GRAPH_LIST);
	assert(body->param_data.param_size == payload - APM_MODULE_PARAM_DATA_SIZE);
	assert(body->num_sub_graphs > 0 && body->num_sub_graphs <= 3);
	for (unsigned int i = 0; i < body->num_sub_graphs; i++) {
		u32 id = body->sub_graph_id_list[i];

		assert(id >= 0x4012 && id <= 0x4014);
		assert(!(seen & 1U << (id - 0x4012)));
		seen |= 1U << (id - 0x4012);
	}
	sends++;
	return seen;
}

#include "vi-park.inc"

int main(void)
{
	struct audioreach_sub_graph tap = { .sub_graph_id = 0x4014 };
	struct audioreach_sub_graph tx = { .sub_graph_id = 0x4013 };
	struct audioreach_sub_graph rx = { .node.next = &tx, .sub_graph_id = 0x4012 };
	struct audioreach_graph_info info = { .sg_list.first = &rx, .num_sub_graphs = 2 };
	struct q6apm apm = { 0 };
	struct audioreach_graph graph = { .info = &info, .apm = &apm };
	const u32 normal[] = { APM_CMD_GRAPH_PREPARE, APM_CMD_GRAPH_START,
			       APM_CMD_GRAPH_STOP, APM_CMD_GRAPH_FLUSH };

	for (unsigned int i = 0; i < sizeof(normal) / sizeof(normal[0]); i++) {
		expected = normal[i];
		assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0, false) == 3);
	}
	graph.uke_vi_capture = true;
	info.num_sub_graphs = 3;
	tx.node.next = &tap;
	for (unsigned int i = 0; i < sizeof(normal) / sizeof(normal[0]); i++) {
		expected = normal[i];
		assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0, false) ==
		       (EXPECT_DEFER ? 3 : 7));
	}
	expected = APM_CMD_GRAPH_START;
	assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0x4013, true) == 2);
	assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0x4013, false) ==
	       (EXPECT_DEFER ? 1 : 5));
	expected = APM_CMD_GRAPH_CLOSE;
	assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0, false) == 7);
	expected = APM_CMD_GRAPH_PREPARE;
	info.num_sub_graphs = 2;
	assert(audioreach_graph_mgmt_cmd_select(&graph, expected, 0, false) == -EINVAL);
	assert(sends == 11);
	puts("FS19xx management packets: playback order, capture deferral and whole-graph close passed.");
	return 0;
}
