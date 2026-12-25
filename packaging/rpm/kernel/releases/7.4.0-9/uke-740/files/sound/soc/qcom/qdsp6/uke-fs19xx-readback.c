// SPDX-License-Identifier: GPL-2.0-only
// Retrieve fixed FS19xx diagnostics without shared memory or configuration writes.
#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/jiffies.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/soc/qcom/apr.h>
#include "q6apm.h"
#include "uke-fs19xx-readback.h"
#include "uke-fs19xx-protocol.h"

struct uke_rb_client {
	spinlock_t lock;
	wait_queue_head_t wait;
	struct uke_rb_query query;
	/* Borrowed under the graph mutex until gpr_free_port drains callbacks. */
	const struct uke_fs19xx_state *staged;
};
/* Never recycle a token during this module lifetime, including timed-out reads.
 * These diagnostics cannot authorize gain or act as a cross-reload safety lease.
 */
static atomic64_t uke_rb_tokens = ATOMIC64_INIT(0);

/* Compare each diagnostic reply while it belongs to this port. */
extern u32 uke_fs19xx_pal_model(const u32 *, const u8 *, const u8 *, const u8 *);
extern u32 uke_fs19xx_pal_r25(const u32 *, const u8 *, const u8 *, const u8 *);

static int uke_rb_observe(struct uke_rb_query *q, const struct uke_rb_envelope *h,
			  const u8 *data, size_t bytes, const struct uke_fs19xx_state *staged)
{
	int complete = uke_rb_reply(q, h, data, bytes);

	static_assert(sizeof(staged->positions) == 4 * sizeof(u32));
	static_assert(sizeof(staged->re25) == 96);
	static_assert(sizeof(staged->tuning) == 5360);
	static_assert(UKE_RB_COIL_BYTES == 96);
	static_assert(UKE_RB_R25_BYTES == 36);
	if (complete && !q->error && q->parameter == UKE_RB_R25_PARAMETER) {
		q->temperature.r25_match = 0;
		if (staged && staged->calibrated &&
		    (staged->status == UKE_FS_RUNNING || staged->status == UKE_FS_PREPARED) &&
		    q->instance == UKE_FS19XX_RX_IID && q->payload_bytes == UKE_RB_R25_BYTES &&
		    bytes >= 20 + UKE_RB_R25_BYTES)
			q->temperature.r25_match =
				uke_fs19xx_pal_r25(staged->positions, staged->re25,
						    staged->tuning, data + 20);
		if (!q->temperature.r25_match)
			uke_rb_cancel(q, -EPROTO);
	}
	if (complete && !q->error && q->parameter == UKE_RB_COIL_PARAMETER &&
	    staged && staged->status == UKE_FS_RUNNING && staged->calibrated &&
	    q->payload_bytes == UKE_RB_COIL_BYTES && bytes >= 20 + UKE_RB_COIL_BYTES)
		q->temperature.coil.model_match =
			uke_fs19xx_pal_model(staged->positions, staged->re25,
					    staged->tuning, data + 20);
	return complete;
}

static int uke_rb_callback(const struct gpr_resp_pkt *reply, void *context, int op)
{
	struct uke_rb_client *client = context;
	struct uke_rb_envelope h;
	unsigned long flags;
	int complete = 0;

	spin_lock_irqsave(&client->lock, flags);
	if (op && client->query.pending) {
		uke_rb_cancel(&client->query, -ENODEV);
		complete = 1;
	} else if (reply && reply->payload_size >= 0) {
		h = (struct uke_rb_envelope) {
			.version = reply->hdr.version,
			.header_words = reply->hdr.hdr_size,
			.packet_bytes = reply->hdr.pkt_size,
			.reserved = reply->hdr.reserved,
			.source_domain = reply->hdr.src_domain,
			.destination_domain = reply->hdr.dest_domain,
			.source_port = reply->hdr.src_port,
			.destination_port = reply->hdr.dest_port,
			.token = reply->hdr.token,
			.opcode = reply->hdr.opcode,
		};
		complete = uke_rb_observe(&client->query, &h, reply->payload,
					   reply->payload_size, client->staged);
	}
	spin_unlock_irqrestore(&client->lock, flags);
	if (complete)
		wake_up(&client->wait);
	return 0;
}

/* Internal integration API, not exported outside the existing APM module.
 * Caller holds the admitted FS19xx graph/owner mutex through this call.
 * gpr_free_port must include the cumulative callback-drain fix0088.
 * Failure is diagnostic only: never reset/reprovision/mute a healthy stream.
 */
static int uke_rb_read(struct q6apm *apm, unsigned int first, unsigned int count,
		unsigned int *enabled, union uke_rb_temperature *temperature,
		const struct uke_fs19xx_state *staged)
{
	struct uke_rb_client *client;
	struct gpr_pkt *packet;
	gpr_port_t *port;
	unsigned long flags;
	u64 last;
	unsigned int index, mask = 0;
	int ret = -EINVAL;
	const size_t request_bytes = uke_rb_request_bytes(first);
	const int packet_bytes = GPR_HDR_SIZE + request_bytes;

	last = atomic64_add_return(count, &uke_rb_tokens);
	if (last > U32_MAX)
		return -EOVERFLOW;
	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	packet = kzalloc(packet_bytes, GFP_KERNEL);
	if (!packet) {
		ret = -ENOMEM;
		goto free_client;
	}
	client->staged = staged;
	spin_lock_init(&client->lock);
	init_waitqueue_head(&client->wait);
	port = gpr_alloc_port(apm->gdev, apm->dev, uke_rb_callback, client);
	if (IS_ERR(port)) {
		ret = PTR_ERR(port);
		goto free_packet;
	}
	for (index = 0; index < count; index++) {
		memset(packet, 0, packet_bytes);
		packet->hdr.version = GPR_PKT_VER;
		packet->hdr.hdr_size = GPR_PKT_HEADER_WORD_SIZE;
		packet->hdr.pkt_size = packet_bytes;
		packet->hdr.src_domain = GPR_DOMAIN_ID_APPS;
		packet->hdr.dest_domain = GPR_DOMAIN_ID_ADSP;
		packet->hdr.src_port = port->id;
		packet->hdr.dest_port = 1;
		packet->hdr.token = last - count + 1 + index;
		packet->hdr.opcode = UKE_RB_GET_CFG;
		spin_lock_irqsave(&client->lock, flags);
		ret = uke_rb_begin(&client->query, port->id, packet->hdr.token,
				   first + index, (u8 *)packet->payload, request_bytes);
		spin_unlock_irqrestore(&client->lock, flags);
		if (ret)
			break;
		ret = gpr_send_port_pkt(port, packet);
		if (ret == packet_bytes)
			wait_event_timeout(client->wait, !READ_ONCE(client->query.pending),
					   msecs_to_jiffies(250));
		spin_lock_irqsave(&client->lock, flags);
		if (ret != packet_bytes)
			uke_rb_cancel(&client->query, ret < 0 ? ret : -EIO);
		else if (client->query.pending)
			uke_rb_cancel(&client->query, -ETIMEDOUT);
		ret = client->query.error;
		if (!ret && temperature)
			*temperature = client->query.temperature;
		else if (!ret && client->query.enabled)
			mask |= 1U << index;
		spin_unlock_irqrestore(&client->lock, flags);
		if (ret)
			break;
	}
	/* No remote buffer address was sent; late replies have no DMA ownership.
	 * Drain callbacks before freeing their private query and wait queue.
	 */
	gpr_free_port(port);
	if (!ret && enabled)
		*enabled = mask;
free_packet:
	kfree(packet);
free_client:
	kfree(client);
	return ret;
}

int q6apm_fs19xx_read_enables(struct q6apm *apm, unsigned int *enabled)
{
	if (!apm || !enabled)
		return -EINVAL;
	*enabled = 0;
	return uke_rb_read(apm, UKE_RB_RX_ENABLE, 2, enabled, NULL, NULL);
}

int q6apm_fs19xx_read_prediction(struct q6apm *apm, struct uke_rb_prediction *temperature)
{
	union uke_rb_temperature sample = {};
	int ret;

	if (!apm || !temperature)
		return -EINVAL;
	ret = uke_rb_read(apm, UKE_RB_RX_PREDICTION, 1, NULL, &sample, NULL);
	*temperature = sample.prediction;
	return ret;
}

int q6apm_fs19xx_read_coil(struct q6apm *apm, struct uke_rb_coil *temperature,
			    const struct uke_fs19xx_state *staged)
{
	union uke_rb_temperature sample = {};
	int ret;

	if (!apm || !temperature)
		return -EINVAL;
	ret = uke_rb_read(apm, UKE_RB_RX_COIL, 1, NULL, &sample, staged);
	*temperature = sample.coil;
	return ret;
}

int q6apm_fs19xx_read_bsg_info(struct q6apm *apm, struct uke_rb_bsg_info *info)
{
	union uke_rb_temperature sample = {};
	int ret;

	if (!apm || !info)
		return -EINVAL;
	ret = uke_rb_read(apm, UKE_RB_RX_BSG_INFO, 1, NULL, &sample, NULL);
	*info = sample.bsg;
	return ret;
}

int q6apm_fs19xx_read_r25(struct q6apm *apm, unsigned int *match,
			 const struct uke_fs19xx_state *staged)
{
	union uke_rb_temperature sample = {};
	int ret;

	if (!match)
		return -EINVAL;
	*match = 0;
	if (!apm || !staged || !staged->calibrated || staged->status != UKE_FS_RUNNING)
		return -ENODATA;
	ret = uke_rb_read(apm, UKE_RB_RX_R25, 1, NULL, &sample, staged);
	if (!ret)
		*match = sample.r25_match;
	return ret;
}

/* Only after APM PREPARE and successful protected DAC mute. */
int q6apm_fs19xx_prepared_r25(struct q6apm *apm, unsigned int *match,
			 const struct uke_fs19xx_state *staged)
{
	union uke_rb_temperature sample = {};
	int ret;

	if (!match)
		return -EINVAL;
	*match = 0;
	if (!apm || !staged || !staged->calibrated || staged->status != UKE_FS_PREPARED)
		return -ENODATA;
	ret = uke_rb_read(apm, UKE_RB_RX_R25, 1, NULL, &sample, staged);
	if (!ret)
		*match = sample.r25_match;
	return ret;
}
