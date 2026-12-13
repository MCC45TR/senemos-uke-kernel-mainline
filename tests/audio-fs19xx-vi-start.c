/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#define GPR_HDR_SIZE 24
#define APM_CMD_HDR_SIZE 16
#define UKE_VI_APM_IID 1
#define UKE_VI_READER_IID 0x6f00
#define UKE_VI_CAPTURE_SUBGRAPH 0x4014
#define APM_CMD_SET_CFG 0x01001006
#define APM_CMD_GRAPH_PREPARE 0x01001001
#define APM_CMD_GRAPH_START 0x01001002
#define APM_PARAM_ID_SUB_GRAPH_LIST 0x08001005
#define PARAM_ID_RD_SH_MEM_CFG 0x08001007
#define U32_MAX UINT32_MAX
#define __free(arg)
#define no_free_ptr(x) (x)
#define IS_ERR(x) (!(x))
#define PTR_ERR(x) ((void)(x), -ENOMEM)
#define guard(kind) lock_operation

struct uke_vi_port {
	bool operation, registered, poisoned, graph_closed, graph_started;
	u32 map_handle, token;
	struct { u32 port; } apm_request;
};

struct apm_module_param_data { u32 module_instance_id, param_id, param_size, error_code; };
struct param_id_rd_sh_mem_cfg { u32 num_frames_per_buffer, metadata_control_flags; };
struct uke_vi_graph_cmd { struct apm_module_param_data parameter; u32 count, subgraph; };
struct uke_vi_endpoint_cmd { struct apm_module_param_data parameter; struct param_id_rd_sh_mem_cfg config; };
struct gpr_pkt { union { struct { u32 opcode, token; } hdr; uint8_t wire[64]; }; };

static unsigned int sends, fail_at;
static struct gpr_pkt packet;

static void lock_operation(bool *lock)
{
	assert(!*lock);
	*lock = true;
}

static struct gpr_pkt *audioreach_alloc_cmd_pkt(u32 bytes, u32 command, u32 token, u32 from, u32 to)
{
	assert(bytes == 24 && from == 0x10000000 && to == UKE_VI_APM_IID);
	memset(&packet, 0, sizeof(packet));
	packet.hdr.opcode = command;
	packet.hdr.token = token;
	return &packet;
}

static int uke_vi_port_apm(struct uke_vi_port *vi, const struct gpr_pkt *pkt)
{
	const void *body = pkt->wire + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	const struct apm_module_param_data *p = body;
	const u32 commands[] = { APM_CMD_SET_CFG, APM_CMD_GRAPH_PREPARE, APM_CMD_GRAPH_START };

	assert(vi->operation && sends < 3 && pkt == &packet);
	assert(pkt->hdr.token == 4 + sends && pkt->hdr.opcode == commands[sends]);
	assert(p->param_size == 8 && !p->error_code);
	if (sends == 0) {
		const struct uke_vi_endpoint_cmd *cfg = body;

		assert(p->module_instance_id == 0x6f00 && p->param_id == PARAM_ID_RD_SH_MEM_CFG);
		assert(!cfg->config.num_frames_per_buffer && !cfg->config.metadata_control_flags);
	} else {
		const struct uke_vi_graph_cmd *graph = body;

		assert(p->module_instance_id == 1 && p->param_id == APM_PARAM_ID_SUB_GRAPH_LIST);
		assert(graph->count == 1 && graph->subgraph == 0x4014);
	}
	if (++sends == fail_at)
		return -ETIMEDOUT;
	vi->graph_started = pkt->hdr.opcode == APM_CMD_GRAPH_START;
	return 0;
}

#include "vi-start.inc"

int main(void)
{
	const struct uke_vi_port ready = {
		.registered = true, .map_handle = 1, .token = 3, .apm_request.port = 0x10000000,
	};
	struct uke_vi_port vi = ready;

	vi.map_handle = 0;
	assert(uke_vi_port_start(&vi) == -EIO && !sends);
	vi = ready;
	vi.poisoned = true;
	assert(uke_vi_port_start(&vi) == -EIO && !sends);
	vi = ready;
	vi.token = U32_MAX - 4;
	assert(uke_vi_port_start(&vi) == -EOVERFLOW && !sends);
	for (fail_at = 0; fail_at <= 3; fail_at++) {
		vi = ready;
		sends = 0;
		assert(uke_vi_port_start(&vi) == (fail_at ? -ETIMEDOUT : 0));
		assert(sends == (fail_at ? fail_at : 3));
		assert(vi.graph_started == !fail_at);
	}
	puts("FS19xx VI: exact endpoint config and private prepare/start sequencing passed.");
	return 0;
}
