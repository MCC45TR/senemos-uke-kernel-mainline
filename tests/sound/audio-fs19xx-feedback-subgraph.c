// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

#include "uke-fs19xx-runtime.h"

typedef unsigned int u32;

#define UKE_FS19XX_RX_MODULE 0x10001111
#define UKE_FS19XX_TX_MODULE 0x10001110
#define UKE_FS19XX_RX_IID 0x4040
#define UKE_FS19XX_TX_IID 0x49fd
#define MODULE_ID_TDM_SINK 0x0700100e
#define MODULE_ID_TDM_SOURCE 0x0700100f
#define MODULE_ID_MFC 0x07001015
#define MODULE_ID_RD_SHARED_MEM_EP 0x07001001
#define IS_ENABLED(config) (config)
#ifndef CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC
#define CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC 0
#endif
#define APM_SUB_GRAPH_DIRECTION_TX 1
#define APM_SUB_GRAPH_DIRECTION_RX 2
#define APM_CMD_GRAPH_START 0x01001002
#define UKE_FS_READY 1

struct list {
	void *first, *next;
};
#define list_for_each_entry(item, head, member) \
	for ((item) = (head)->first; (item); (item) = (item)->member.next)
#define guard(lock) (void)

struct audioreach_module {
	struct list node;
	u32 module_id, instance_id, src_mod_inst_id;
	u32 max_ip_port, max_op_port, num_connections;
	u32 src_mod_op_port_id[2], dst_mod_inst_id[2], dst_mod_ip_port_id[2];
	u32 hw_interface_type, hw_interface_idx, slot_mask, nslots_per_frame;
	u32 slot_width, sync_src, data_format, ctrl_data_out_enable;
	u32 sync_mode, ctrl_invert_sync_pulse, ctrl_sync_data_delay, active_lane_mask;
	struct {
		u32 first_instance, second_instance, first_port, second_port, intent, heap;
	} ctrl_link;
};

struct audioreach_container {
	struct list node, modules_list;
	u32 capability_id, proc_domain, graph_pos;
	u32 container_id, stack_size, num_modules;
};

struct audioreach_sub_graph {
	struct list node, container_list;
	u32 direction, scenario_id, sub_graph_id;
	u32 num_containers, perf_mode;
};

struct graph_info { struct list sg_list; u32 num_sub_graphs; };
struct q6apm_fs19xx {
	bool admitted, removing;
	int lock;
	struct audioreach_graph *owner;
	struct { int status; } data;
};
struct q6apm { struct q6apm_fs19xx *fs19xx; };
struct audioreach_graph {
	struct q6apm *apm;
	struct graph_info *info;
	u32 id;
	bool uke_vi_capture;
};

static int gate_calls, start_calls, start_error;
static int fs19xx_wait_initial_ready(struct q6apm_fs19xx *fs)
{
	assert(fs->admitted);
	return 0;
}

static int fs19xx_gate(unsigned int mode)
{
	assert(!mode);
	gate_calls++;
	return 0;
}

static int audioreach_graph_mgmt_cmd_select(struct audioreach_graph *graph,
					   u32 command, u32 subgraph, bool feedback_only)
{
	assert(graph->apm->fs19xx->owner == graph);
	assert(command == APM_CMD_GRAPH_START && subgraph == 0x4013);
	assert(feedback_only == (start_calls == 0));
	start_calls++;
	return start_calls == 1 ? start_error : 0;
}

#include "claim.inc"
#include "start.inc"

static void initialize_module(struct audioreach_module *module, u32 type, u32 id,
			      u32 input, u32 output, u32 destination, u32 lane)
{
	*module = (struct audioreach_module) {
		.module_id = type, .instance_id = id, .src_mod_inst_id = id,
		.max_ip_port = input, .max_op_port = output, .num_connections = !!destination,
		.src_mod_op_port_id = { 1 }, .dst_mod_inst_id = { destination },
		.dst_mod_ip_port_id = { 2 }, .hw_interface_type = 3, .slot_mask = 15,
		.nslots_per_frame = 4, .slot_width = 32, .sync_src = 1, .data_format = 1,
		.ctrl_data_out_enable = 1, .ctrl_sync_data_delay = 1, .active_lane_mask = lane,
	};
}

enum capture_case {
	NO_CAPTURE,
	CAPTURE_MATCHED,
	CAPTURE_WRONG_TAP_PORT,
	CAPTURE_WRONG_TAP_DESTINATION,
	CAPTURE_WRONG_CONTAINER,
	CAPTURE_WRONG_DIRECTION,
	CAPTURE_WRONG_SLOT,
	CAPTURE_WRONG_IMCL,
	CAPTURE_WRONG_GROUP_COUNT,
	CAPTURE_WRONG_STACK,
};

static void check_graph(u32 playback_id, u32 feedback_id, bool reject, int failed_start,
			enum capture_case kind)
{
	struct audioreach_module modules[7];
	struct audioreach_container playback = {
		.modules_list.first = &modules[0], .capability_id = 0x0b001001,
		.proc_domain = 2, .graph_pos = 4, .container_id = 0x5012,
		.stack_size = 8192, .num_modules = 3,
	};
	struct audioreach_container feedback = playback;
	struct audioreach_container capture = playback;
	struct audioreach_sub_graph tx = {
		.container_list.first = &feedback, .direction = 1,
		.scenario_id = 0xffffffffU, .sub_graph_id = feedback_id,
		.num_containers = 1, .perf_mode = 2,
	};
	struct audioreach_sub_graph rx = {
		.node.next = &tx, .container_list.first = &playback, .direction = 2,
		.scenario_id = 0xffffffffU, .sub_graph_id = playback_id,
		.num_containers = 1, .perf_mode = 2,
	};
	struct audioreach_sub_graph tap = {
		.container_list.first = &capture, .direction = 1,
		.scenario_id = 0xffffffffU, .sub_graph_id = 0x4014,
		.num_containers = 1, .perf_mode = 2,
	};
	struct graph_info info = { .sg_list.first = &rx, .num_sub_graphs = 2 };
	struct q6apm_fs19xx protection = { .admitted = true, .data.status = UKE_FS_READY };
	struct q6apm apm = { .fs19xx = &protection };
	struct audioreach_graph graph = { .apm = &apm, .info = &info, .id = 40 };

	initialize_module(&modules[0], MODULE_ID_MFC, 0x442e, 1, 1, 0x4040, 0);
	initialize_module(&modules[1], UKE_FS19XX_RX_MODULE, 0x4040, 1, 1, 0x4433, 0);
	initialize_module(&modules[2], MODULE_ID_TDM_SINK, 0x4433, 1, 0, 0, 2);
	initialize_module(&modules[3], MODULE_ID_TDM_SOURCE, 0x4960, 0, 1, 0x49fd, 1);
	initialize_module(&modules[4], UKE_FS19XX_TX_MODULE, 0x49fd, 1, 1, 0, 0);
	modules[0].node.next = &modules[1];
	modules[1].node.next = &modules[2];
	modules[3].node.next = &modules[4];
	modules[1].ctrl_link.first_instance = 0x4040;
	modules[1].ctrl_link.second_instance = 0x49fd;
	modules[1].ctrl_link.first_port = 0x80000000;
	modules[1].ctrl_link.second_port = 0x80000000;
	modules[1].ctrl_link.intent = 0x08001231;
	modules[1].ctrl_link.heap = 1;
	feedback.modules_list.first = &modules[3];
	feedback.container_id = 0x5013;
	feedback.stack_size = 16384;
	feedback.num_modules = 2;
	if (kind != NO_CAPTURE) {
		info.num_sub_graphs = 3;
		tx.node.next = &tap;
		feedback.num_modules = 3;
		capture.container_id = 0x5014;
		capture.num_modules = 1;
		capture.modules_list.first = &modules[6];
		initialize_module(&modules[5], 0x07001011, 0x4763, 1, 2, 0x49fd, 0);
		initialize_module(&modules[6], MODULE_ID_RD_SHARED_MEM_EP, 0x6f00, 1, 0, 0, 0);
		modules[3].dst_mod_inst_id[0] = 0x4763;
		modules[4].node.next = &modules[5];
		modules[5].num_connections = 2;
		modules[5].src_mod_op_port_id[1] = 3;
		modules[5].dst_mod_inst_id[1] = 0x6f00;
		modules[5].dst_mod_ip_port_id[1] = 2;
		switch (kind) {
		case CAPTURE_WRONG_TAP_PORT: modules[5].src_mod_op_port_id[1] = 1; break;
		case CAPTURE_WRONG_TAP_DESTINATION: modules[5].dst_mod_inst_id[1] = 0x49fd; break;
		case CAPTURE_WRONG_CONTAINER: capture.container_id = 0x5013; break;
		case CAPTURE_WRONG_DIRECTION: tap.direction = 2; break;
		case CAPTURE_WRONG_SLOT: modules[3].active_lane_mask = 2; break;
		case CAPTURE_WRONG_IMCL: modules[1].ctrl_link.second_instance = 0x6f00; break;
		case CAPTURE_WRONG_GROUP_COUNT: info.num_sub_graphs = 2; break;
		case CAPTURE_WRONG_STACK: capture.stack_size = 16384; break;
		default: break;
		}
	}
	gate_calls = start_calls = 0;
	start_error = failed_start;

	assert(q6apm_fs19xx_claim(&graph) == (reject ? -EINVAL : 0));
	assert(gate_calls == !reject);
	assert(protection.owner == (reject ? NULL : &graph));
	assert(graph.uke_vi_capture == (!reject && kind != NO_CAPTURE));
	if (kind == NO_CAPTURE && playback_id == 0x4012 && feedback_id == 0x4013) {
		assert(q6apm_fs19xx_start_feedback(&graph) == failed_start);
		assert(start_calls == (failed_start ? 1 : 2));
	}
}

int main(void)
{
	check_graph(0x4012, 0x4013, false, 0, NO_CAPTURE);
	check_graph(0x4012, 0x4013, false, -ETIMEDOUT, NO_CAPTURE);
	check_graph(0x4012, 0x4014, EXPECT_ID_CHECK, 0, NO_CAPTURE);
	check_graph(0x4013, 0x4012, EXPECT_ID_CHECK, 0, NO_CAPTURE);
	check_graph(0x4013, 0x4013, EXPECT_ID_CHECK, 0, NO_CAPTURE);
	check_graph(0x4014, 0x4013, EXPECT_ID_CHECK, 0, NO_CAPTURE);
#ifdef EXPECT_CAPTURE_CHECK
	check_graph(0x4012, 0x4013, !EXPECT_CAPTURE_CHECK, 0, CAPTURE_MATCHED);
	for (enum capture_case kind = CAPTURE_WRONG_TAP_PORT; kind <= CAPTURE_WRONG_STACK; kind++)
		check_graph(0x4012, 0x4013, true, 0, kind);
#endif
	return 0;
}
