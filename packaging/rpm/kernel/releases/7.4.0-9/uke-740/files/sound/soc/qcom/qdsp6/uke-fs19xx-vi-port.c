// SPDX-License-Identifier: GPL-2.0-only

#include <linux/completion.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

#include "audioreach.h"
#include "uke-fs19xx-bsg.h"
#include "uke-fs19xx-vi-apm.h"
#include "uke-fs19xx-vi-port.h"

#define CREATE_TRACE_POINTS
#include <trace/events/uke_fs19xx_vi.h>

#define UKE_VI_READER_IID 0x6f00
#define UKE_VI_CAPTURE_SUBGRAPH 0x4014
#define UKE_VI_FRONTEND_SID 1
#define UKE_VI_TIMEOUT_MS 1000
#define UKE_VI_TOKEN_RANGE 16

/* GPR port IDs can be reused while an old reply is still in transit. */
static atomic64_t uke_vi_port_epoch = ATOMIC64_INIT(0);

static_assert(UKE_VI_APM_IID == APM_MODULE_INSTANCE_ID);
static_assert(UKE_VI_APM_MAP == APM_CMD_SHARED_MEM_MAP_REGIONS);
static_assert(UKE_VI_APM_MAP_DONE == APM_CMD_RSP_SHARED_MEM_MAP_REGIONS);
static_assert(UKE_VI_APM_UNMAP == APM_CMD_SHARED_MEM_UNMAP_REGIONS);
static_assert(UKE_VI_APM_CLOSE == APM_CMD_GRAPH_CLOSE);
static_assert(UKE_VI_APM_BASIC_RSP == GPR_BASIC_RSP_RESULT);

struct uke_vi_map_cmd {
	struct apm_cmd_shared_mem_map_regions command;
	struct apm_shared_map_region_payload region;
};

struct uke_vi_graph_cmd {
	struct apm_module_param_data parameter;
	u32 count;
	u32 subgraph;
};

static_assert(sizeof(struct uke_vi_map_cmd) == 20);
static_assert(sizeof(struct uke_vi_graph_cmd) == 24);

struct uke_vi_endpoint_cmd {
	struct apm_module_param_data parameter;
	struct param_id_rd_sh_mem_cfg config;
};

static_assert(sizeof(struct uke_vi_endpoint_cmd) == 24);
static_assert(UKE_VI_PROBE_BYTES <= UKE_VI_MAX_READ_BYTES);
static_assert(UKE_VI_PROBE_BYTES % 64 == 0);

struct uke_vi_port {
	gpr_port_t *port;
	/* Serialize caller operations; never acquire this mutex in the callback. */
	struct mutex operation;
	spinlock_t reply_lock;
	struct completion done;
	struct uke_vi_read registration;
	struct uke_vi_read request;
	struct uke_vi_read apm_request;
	u32 token, apm_command, map_handle;
	dma_addr_t address;
	enum uke_vi_pcm_layout format, reply_format;
	bool waiting_register, registered, waiting_read, poisoned;
	bool read_format_changed;
	bool mapping_unknown, graph_started, graph_closed;
	int reply;
};

static void uke_vi_handle_apm(struct uke_vi_port *vi, const struct uke_rb_envelope *hdr,
			      const u8 *payload, size_t bytes)
{
	u32 handle = 0;
	int ret;

	ret = uke_vi_apm_reply(hdr, &vi->apm_request, vi->apm_command,
			       payload, bytes, &handle);
	if (ret == -ENOENT)
		return;
	if (!ret) {
		switch (vi->apm_command) {
		case UKE_VI_APM_MAP:
			vi->map_handle = handle;
			vi->mapping_unknown = false;
			break;
		case APM_CMD_GRAPH_START:
			vi->graph_started = true;
			break;
		case UKE_VI_APM_CLOSE:
			vi->graph_started = false;
			vi->graph_closed = true;
			break;
		case UKE_VI_APM_UNMAP:
			vi->map_handle = 0;
			break;
		}
	}
	vi->reply = ret;
	vi->apm_command = 0;
	complete(&vi->done);
}

static void uke_vi_handle_registration(struct uke_vi_port *vi,
				       const struct uke_rb_envelope *hdr,
				       const u8 *payload, size_t bytes)
{
	if (!vi->waiting_register || !uke_vi_matches(hdr, &vi->registration,
						     GPR_BASIC_RSP_RESULT))
		return;
	if (!payload || !uke_vi_envelope_valid(hdr, bytes, 8) ||
	    uke_rb_word(payload) != APM_CMD_REGISTER_MODULE_EVENTS)
		vi->reply = -EPROTO;
	else
		vi->reply = uke_rb_word(payload + 4) ? -EREMOTEIO : 0;
	vi->waiting_register = false;
	vi->registered = !vi->reply;
	complete(&vi->done);
}

static void uke_vi_trace_format(const struct uke_rb_envelope *hdr, const u8 *data,
				size_t bytes, int result)
{
	u32 descriptor[UKE_VI_FORMAT_BYTES / sizeof(u32)] = {};
	bool present;
	unsigned int i;

	if (!trace_uke_vi_format_enabled())
		return;

	present = result != -ENOENT && data &&
		  uke_vi_envelope_valid(hdr, bytes, UKE_VI_FORMAT_BYTES);
	if (present)
		for (i = 0; i < ARRAY_SIZE(descriptor); i++)
			descriptor[i] = uke_rb_word(data + i * sizeof(u32));

	trace_uke_vi_format(result, present, descriptor);
}

static void uke_vi_trace_read_done(const struct uke_vi_port *vi,
				   const u8 *data, int result)
{
	u32 pcm_bytes = 0, dsp_frames = 0;
	bool counts_valid;

	if (!trace_uke_vi_read_done_enabled())
		return;

	/* Both results are reached only after validating the entire completion. */
	counts_valid = result > 0 || result == -ENODATA;
	if (counts_valid) {
		pcm_bytes = uke_rb_word(data + 16);
		dsp_frames = uke_rb_word(data + 32);
	}
	trace_uke_vi_read_done(result, vi->format != UKE_VI_PCM_NONE, vi->read_format_changed,
			      counts_valid, pcm_bytes, dsp_frames);
}

static int uke_vi_port_callback(const struct gpr_resp_pkt *packet, void *priv, int op)
{
	struct uke_vi_port *vi = priv;
	enum uke_vi_pcm_layout layout = UKE_VI_PCM_NONE;
	const struct gpr_hdr *gpr = &packet->hdr;
	struct uke_rb_envelope hdr = {
		.version = gpr->version,
		.header_words = gpr->hdr_size,
		.packet_bytes = gpr->pkt_size,
		.reserved = gpr->reserved,
		.source_domain = gpr->src_domain,
		.destination_domain = gpr->dest_domain,
		.source_port = gpr->src_port,
		.destination_port = gpr->dest_port,
		.token = gpr->token,
		.opcode = gpr->opcode,
	};
	size_t bytes;
	int ret;

	if (packet->payload_size < 0)
		return 0;
	bytes = packet->payload_size;
	guard(spinlock)(&vi->reply_lock);
	switch (hdr.opcode) {
	case GPR_BASIC_RSP_RESULT:
		uke_vi_handle_registration(vi, &hdr, packet->payload, bytes);
		fallthrough;
	case UKE_VI_APM_MAP_DONE:
		uke_vi_handle_apm(vi, &hdr, packet->payload, bytes);
		break;
	case UKE_VI_FORMAT_EVENT:
		if (!vi->waiting_register && !vi->registered)
			break;
		ret = uke_vi_check_format(&hdr, &vi->registration, packet->payload, bytes, &layout);
		uke_vi_trace_format(&hdr, packet->payload, bytes, ret);
		if (ret == -ENOENT)
			break;
		if (vi->waiting_read && (vi->format != UKE_VI_PCM_NONE || ret))
			vi->read_format_changed = true;
		vi->format = layout;
		break;
	case UKE_VI_READ_DONE:
		if (!vi->waiting_read)
			break;
		ret = uke_vi_read_frames(&hdr, &vi->request,
						 vi->format != UKE_VI_PCM_NONE &&
						 !vi->read_format_changed,
					 packet->payload, bytes);
		if (ret == -ENOENT)
			break;
		uke_vi_trace_read_done(vi, packet->payload, ret);
		vi->waiting_read = false;
		/* Freeze the admitted layout with the correlated buffer completion. */
		if (ret > 0)
			vi->reply_format = vi->format;
		vi->reply = ret;
		complete(&vi->done);
		break;
	}
	return 0;
}

struct uke_vi_port *uke_vi_port_open(gpr_device_t *gdev, struct device *dev)
{
	struct uke_vi_port *vi __free(kfree) = kzalloc_obj(*vi);
	u64 epoch;

	if (!vi)
		return ERR_PTR(-ENOMEM);
	epoch = atomic64_inc_return(&uke_vi_port_epoch);
	if (epoch > (UKE_BSG_TOKEN_BASE - 1) / UKE_VI_TOKEN_RANGE)
		return ERR_PTR(-EOVERFLOW);
	mutex_init(&vi->operation);
	spin_lock_init(&vi->reply_lock);
	init_completion(&vi->done);
	vi->port = gpr_alloc_port(gdev, dev, uke_vi_port_callback, vi);
	if (IS_ERR(vi->port))
		return ERR_CAST(vi->port);
	vi->registration.endpoint = UKE_VI_READER_IID;
	vi->registration.port = vi->port->id;
	vi->registration.token = (epoch - 1) * UKE_VI_TOKEN_RANGE + 1;
	vi->request = vi->registration;
	vi->apm_request.endpoint = UKE_VI_APM_IID;
	vi->apm_request.port = vi->port->id;
	vi->token = vi->registration.token;
	return no_free_ptr(vi);
}

static int uke_vi_port_exchange(struct uke_vi_port *vi, const struct gpr_pkt *pkt)
{
	int send_ret = gpr_send_port_pkt(vi->port, pkt);
	int ret;

	if (send_ret >= 0)
		wait_for_completion_timeout(&vi->done, msecs_to_jiffies(UKE_VI_TIMEOUT_MS));
	guard(spinlock)(&vi->reply_lock);
	ret = send_ret < 0 ? send_ret : vi->reply;
	/* A late reply must never become the result of a later request. */
	if (ret < 0) {
		vi->waiting_register = false;
		vi->waiting_read = false;
		vi->apm_command = 0;
		vi->poisoned = true;
	}
	if (send_ret < 0 && pkt->hdr.opcode == UKE_VI_APM_MAP)
		vi->mapping_unknown = false;
	return ret;
}

static int uke_vi_port_apm(struct uke_vi_port *vi, const struct gpr_pkt *pkt)
{
	scoped_guard(spinlock, &vi->reply_lock) {
		vi->apm_request.token = pkt->hdr.token;
		vi->apm_command = pkt->hdr.opcode;
		if (vi->apm_command == UKE_VI_APM_MAP)
			vi->mapping_unknown = true;
		vi->reply = -ETIMEDOUT;
		reinit_completion(&vi->done);
	}
	return uke_vi_port_exchange(vi, pkt);
}

int uke_vi_port_map(struct uke_vi_port *vi, dma_addr_t address)
{
	struct uke_vi_map_cmd *body;
	struct gpr_pkt *pkt __free(kfree) = NULL;

	if (upper_32_bits(address) || !IS_ALIGNED(address, UKE_VI_MAX_READ_BYTES))
		return -EINVAL;
	guard(mutex)(&vi->operation);
	if (vi->poisoned || vi->graph_closed)
		return -EIO;
	if (vi->map_handle)
		return -EALREADY;
	if (vi->token == U32_MAX)
		return -EOVERFLOW;
	pkt = audioreach_alloc_pkt(sizeof(*body), UKE_VI_APM_MAP, ++vi->token,
				   vi->apm_request.port, UKE_VI_APM_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	body = (void *)pkt + GPR_HDR_SIZE;
	body->command.mem_pool_id = APM_MEMORY_MAP_SHMEM8_4K_POOL;
	body->command.num_regions = 1;
	body->region.shm_addr_lsw = lower_32_bits(address);
	body->region.shm_addr_msw = UKE_VI_FRONTEND_SID;
	body->region.mem_size_bytes = UKE_VI_MAX_READ_BYTES;
	vi->address = address;
	return uke_vi_port_apm(vi, pkt);
}

int uke_vi_port_register_format(struct uke_vi_port *vi)
{
	struct apm_module_register_events *event;
	struct gpr_pkt *pkt __free(kfree) = NULL;

	guard(mutex)(&vi->operation);
	scoped_guard(spinlock, &vi->reply_lock) {
		if (vi->poisoned || vi->graph_closed)
			return -EIO;
		if (vi->registered)
			return -EALREADY;
	}
	pkt = audioreach_alloc_cmd_pkt(sizeof(*event), APM_CMD_REGISTER_MODULE_EVENTS,
				     vi->registration.token, vi->registration.port,
				     UKE_VI_READER_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	event = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	event->module_instance_id = UKE_VI_READER_IID;
	event->event_id = UKE_VI_FORMAT_EVENT;
	event->is_register = 1;
	scoped_guard(spinlock, &vi->reply_lock) {
		vi->reply = -ETIMEDOUT;
		vi->waiting_register = true;
		reinit_completion(&vi->done);
	}
	return uke_vi_port_exchange(vi, pkt);
}

int uke_vi_port_read(struct uke_vi_port *vi, enum uke_vi_pcm_layout *layout)
{
	struct data_cmd_rd_sh_mem_ep_data_buffer_v2 *buffer;
	struct gpr_pkt *pkt __free(kfree) = NULL;
	u32 token;
	int ret;

	guard(mutex)(&vi->operation);
	scoped_guard(spinlock, &vi->reply_lock) {
		if (!vi->graph_started || vi->poisoned)
			return -EIO;
		/* Preserve transaction IDs for graph close and unmap. */
		if (vi->token >= U32_MAX - 2)
			return -EOVERFLOW;
		token = ++vi->token;
	}
	pkt = audioreach_alloc_pkt(sizeof(*buffer), DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2,
				   token, vi->registration.port, UKE_VI_READER_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	buffer = (void *)pkt + GPR_HDR_SIZE;
	buffer->buf_addr_lsw = lower_32_bits(vi->address);
	buffer->buf_addr_msw = UKE_VI_FRONTEND_SID;
	buffer->mem_map_handle = vi->map_handle;
	buffer->buf_size = UKE_VI_PROBE_BYTES;
	scoped_guard(spinlock, &vi->reply_lock) {
		vi->request.token = token;
		vi->request.address_low = buffer->buf_addr_lsw;
		vi->request.address_high = buffer->buf_addr_msw;
		vi->request.map_handle = buffer->mem_map_handle;
		vi->request.capacity = buffer->buf_size;
		vi->reply_format = UKE_VI_PCM_NONE;
		vi->read_format_changed = false;
		vi->reply = -ETIMEDOUT;
		vi->waiting_read = true;
		reinit_completion(&vi->done);
	}
	ret = uke_vi_port_exchange(vi, pkt);
	if (ret > 0) {
		scoped_guard(spinlock, &vi->reply_lock)
			*layout = vi->reply_format;
		dma_rmb();
	}
	return ret;
}

static int uke_vi_port_graph_cmd(struct uke_vi_port *vi, u32 command)
{
	struct uke_vi_graph_cmd *body;
	struct gpr_pkt *pkt __free(kfree) = NULL;

	if (vi->token == U32_MAX)
		return -EOVERFLOW;
	pkt = audioreach_alloc_cmd_pkt(sizeof(*body), command, ++vi->token,
				       vi->apm_request.port, UKE_VI_APM_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	body = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	body->parameter.module_instance_id = UKE_VI_APM_IID;
	body->parameter.param_id = APM_PARAM_ID_SUB_GRAPH_LIST;
	body->parameter.param_size = sizeof(body->count) + sizeof(body->subgraph);
	body->count = 1;
	body->subgraph = UKE_VI_CAPTURE_SUBGRAPH;
	return uke_vi_port_apm(vi, pkt);
}

static int uke_vi_port_endpoint_cfg(struct uke_vi_port *vi)
{
	struct uke_vi_endpoint_cmd *body;
	struct gpr_pkt *pkt __free(kfree) = NULL;

	pkt = audioreach_alloc_cmd_pkt(sizeof(*body), APM_CMD_SET_CFG, ++vi->token,
				       vi->apm_request.port, UKE_VI_APM_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	body = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	body->parameter.module_instance_id = UKE_VI_READER_IID;
	body->parameter.param_id = PARAM_ID_RD_SH_MEM_CFG;
	body->parameter.param_size = sizeof(body->config);
	/* Select the asynchronous media-format event and the bare read payload. */
	body->config.num_frames_per_buffer = 0;
	body->config.metadata_control_flags = 0;
	return uke_vi_port_apm(vi, pkt);
}

int uke_vi_port_start(struct uke_vi_port *vi)
{
	int ret;

	guard(mutex)(&vi->operation);
	if (!vi->registered || !vi->map_handle || vi->poisoned || vi->graph_closed)
		return -EIO;
	if (vi->graph_started)
		return -EALREADY;
	/* Reserve three start and two teardown transaction IDs. */
	if (vi->token > U32_MAX - 5)
		return -EOVERFLOW;
	ret = uke_vi_port_endpoint_cfg(vi);
	if (ret)
		return ret;
	ret = uke_vi_port_graph_cmd(vi, APM_CMD_GRAPH_PREPARE);
	if (ret)
		return ret;
	return uke_vi_port_graph_cmd(vi, APM_CMD_GRAPH_START);
}

static int uke_vi_port_unmap(struct uke_vi_port *vi)
{
	struct apm_cmd_shared_mem_unmap_regions *body;
	struct gpr_pkt *pkt __free(kfree) = NULL;

	if (vi->token == U32_MAX)
		return -EOVERFLOW;
	pkt = audioreach_alloc_pkt(sizeof(*body), UKE_VI_APM_UNMAP, ++vi->token,
				   vi->apm_request.port, UKE_VI_APM_IID);
	if (IS_ERR(pkt))
		return PTR_ERR(no_free_ptr(pkt));
	body = (void *)pkt + GPR_HDR_SIZE;
	body->mem_map_handle = vi->map_handle;
	return uke_vi_port_apm(vi, pkt);
}

int uke_vi_port_close(struct uke_vi_port *vi, bool *graph_closed)
{
	int ret;

	scoped_guard(mutex, &vi->operation) {
		*graph_closed = vi->graph_closed;
		if (!vi->graph_closed) {
			ret = uke_vi_port_graph_cmd(vi, UKE_VI_APM_CLOSE);
			if (ret)
				return ret;
		}
		*graph_closed = true;
		if (vi->mapping_unknown)
			return -EAGAIN;
		if (vi->map_handle) {
			ret = uke_vi_port_unmap(vi);
			if (ret)
				return ret;
		}
	}
	uke_vi_port_detach(vi);
	return 0;
}

void uke_vi_port_detach(struct uke_vi_port *vi)
{
	gpr_free_port(vi->port);
	kfree(vi);
}
