// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2022, The Linux Foundation. All rights reserved.
 * Copyright (c) 2023, Linaro Ltd
 */
#include <linux/atomic.h>
#include <linux/bits.h>
#include <linux/completion.h>
#include <linux/hex.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/overflow.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/rpmsg.h>
#include <linux/slab.h>
#include <linux/soc/qcom/pdr.h>
#include <linux/debugfs.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#define CREATE_TRACE_POINTS
#include "pmic_pdcharger_ulog.h"

#define MSG_OWNER_CHG_ULOG		32778
#define MSG_TYPE_REQ_RESP		1

#define GET_CHG_ULOG_REQ		0x18
#define SET_CHG_ULOG_PROP_REQ		0x19

#define LOG_DEFAULT_TIME_MS		1000

#define MAX_ULOG_SIZE			8192
#define UKE_PEER_REPLY_TIMEOUT_MS	2000
#define UKE_PEER_VENDOR_ID		0x2717
#define UKE_PEER_VERDICT_COMMAND	6

enum uke_peer_log_state {
	UKE_PEER_IDLE,
	UKE_PEER_WAITING,
	UKE_PEER_READY,
	UKE_PEER_DRAINING,
	UKE_PEER_REMOVED,
};

struct uke_peer_log_clock {
	u64 first;
	u64 last;
	u64 cmd6_last;
	unsigned int radix;
	unsigned int records;
	unsigned int cmd6_records;
};

struct uke_peer_log_summary {
	struct uke_peer_log_clock clock;
	size_t payload_bytes;
	unsigned int complete_lines;
	unsigned int metadata_records;
	unsigned int xiaomi_cmd6_records;
	bool reply_nul;
	bool partial_line;
};

struct uke_peer_log {
	struct mutex request_lock;
	spinlock_t state_lock;
	struct completion reply;
	enum uke_peer_log_state state;
	struct uke_peer_log_summary summary;
	struct uke_peer_log_clock published_clock;
	u64 instance;
	u64 receipt;
	u64 clock_receipt;
};

struct pmic_pdcharger_ulog_hdr {
	__le32 owner;
	__le32 type;
	__le32 opcode;
};

struct pmic_pdcharger_ulog {
	struct rpmsg_device *rpdev;
	struct delayed_work ulog_work;
	struct uke_peer_log *peer;
};

struct get_ulog_req_msg {
	struct pmic_pdcharger_ulog_hdr	hdr;
	__le32				log_size;
};

struct get_ulog_resp_msg {
	struct pmic_pdcharger_ulog_hdr	hdr;
	u8				buf[MAX_ULOG_SIZE];
};

static atomic64_t uke_peer_instance = ATOMIC64_INIT(0);
static const char uke_peer_log_header_prefix[] =
	"Warn: pe_vdm_cust_cmd_verified_ack_init: pe_vdm_cust_cmd_verified_ack_init.vdm_hdr =0x";

static int pmic_pdcharger_ulog_request(struct pmic_pdcharger_ulog *pg)
{
	struct get_ulog_req_msg req_msg = {
		.hdr = {
			.owner = cpu_to_le32(MSG_OWNER_CHG_ULOG),
			.type = cpu_to_le32(MSG_TYPE_REQ_RESP),
			.opcode = cpu_to_le32(GET_CHG_ULOG_REQ)
		},
		.log_size = cpu_to_le32(MAX_ULOG_SIZE)
	};

	if (pg->peer)
		return rpmsg_trysend(pg->rpdev->ept, &req_msg, sizeof(req_msg));

	return rpmsg_send(pg->rpdev->ept, &req_msg, sizeof(req_msg));
}

/* Accept only the complete OEM metadata line, never its adjacent data words. */
static bool uke_peer_log_header(const char *line, const char *end, u32 *header)
{
	static const char count[] = " NumberOfDataObject=";
	const char *start, *pos;
	u32 value = 0;
	int digit;

	if (end > line && end[-1] == '\r')
		end--;

	start = strnstr(line, uke_peer_log_header_prefix, end - line);
	if (!start)
		return false;
	start += sizeof(uke_peer_log_header_prefix) - 1;

	for (pos = start; pos < end; pos++) {
		digit = hex_to_bin(*pos);
		if (digit < 0)
			break;
		if (pos - start == 8)
			return false;
		value = (value << 4) | digit;
	}

	if (pos == start || end - pos != sizeof(count) ||
	    memcmp(pos, count, sizeof(count) - 1) ||
	    end[-1] < '1' || end[-1] > '7')
		return false;

	*header = value;
	return true;
}

static bool uke_peer_log_timestamp(const char *line, const char *end, u64 *ticks,
				   unsigned int *radix, const char **message)
{
	unsigned int base = 10, digits = 0;
	u64 clock = 0;

	if (end - line >= 2 && line[0] == '0' && line[1] == 'x') {
		base = 16;
		line += 2;
	}

	for (; line < end && *line != ':'; line++) {
		unsigned int digit;

		if (*line >= '0' && *line <= '9')
			digit = *line - '0';
		else if (base == 16 && *line >= 'A' && *line <= 'F')
			digit = *line - 'A' + 10;
		else
			return false;
		digits++;
		if (digits > (base == 16 ? 16 : 20) ||
		    check_mul_overflow(clock, base, &clock) ||
		    check_add_overflow(clock, digit, &clock))
			return false;
	}

	if (!digits || (base == 16 && digits != 16) || end - line <= 2 || line[1] != ' ')
		return false;

	*ticks = clock;
	*radix = base;
	*message = line + 2;
	return true;
}

static void uke_peer_log_record_clock(const char *line, const char *end, bool cmd6,
				      struct uke_peer_log_clock *clock)
{
	size_t prefix = sizeof(uke_peer_log_header_prefix) - 1;
	const char *message;
	unsigned int radix;
	u64 ticks;

	if (!uke_peer_log_timestamp(line, end, &ticks, &radix, &message))
		return;
	if (clock->radix && (radix != clock->radix || ticks < clock->last))
		return;
	if (!clock->records) {
		clock->first = ticks;
		clock->radix = radix;
	}
	clock->last = ticks;
	clock->records++;
	if (cmd6 && end - message >= prefix &&
	    !memcmp(message, uke_peer_log_header_prefix, prefix)) {
		clock->cmd6_last = ticks;
		clock->cmd6_records++;
	}
}

static void uke_peer_log_summarize(const u8 *payload, struct uke_peer_log_summary *summary)
{
	const char *line = (const char *)payload;
	const char *nul = memchr(line, '\0', MAX_ULOG_SIZE);
	const char *end = nul ? nul : line + MAX_ULOG_SIZE;
	const char *newline;
	u32 header;

	summary->reply_nul = !!nul;
	summary->payload_bytes = end - line;

	while ((newline = memchr(line, '\n', end - line))) {
		bool cmd6 = false;

		summary->complete_lines++;
		if (uke_peer_log_header(line, newline, &header)) {
			summary->metadata_records++;
			cmd6 = (header >> 16) == UKE_PEER_VENDOR_ID &&
			       !(header & BIT(15)) &&
			       (header & 0x1f) == UKE_PEER_VERDICT_COMMAND;
			if (cmd6)
				summary->xiaomi_cmd6_records++;
		}
		uke_peer_log_record_clock(line, newline, cmd6, &summary->clock);
		line = newline + 1;
	}
	summary->partial_line = line != end;
}

static void uke_peer_log_receive(struct uke_peer_log *peer, const u8 *payload)
{
	unsigned long flags;

	spin_lock_irqsave(&peer->state_lock, flags);
	switch (peer->state) {
	case UKE_PEER_WAITING:
		memset(&peer->summary, 0, sizeof(peer->summary));
		uke_peer_log_summarize(payload, &peer->summary);
		peer->receipt++;
		peer->state = UKE_PEER_READY;
		complete(&peer->reply);
		break;
	case UKE_PEER_DRAINING:
		/* The earlier unnumbered request still owns this reply. */
		peer->state = UKE_PEER_IDLE;
		break;
	default:
		break;
	}
	spin_unlock_irqrestore(&peer->state_lock, flags);
}

static ssize_t uke_mifc_peer_log_show(struct device *dev, struct device_attribute *attr,
				    char *buf)
{
	struct pmic_pdcharger_ulog *pg = dev_get_drvdata(dev);
	struct uke_peer_log *peer = pg->peer;
	struct uke_peer_log_summary summary;
	unsigned long flags;
	long waited = 0;
	ssize_t result;
	u64 receipt;
	int ret;

	if (!mutex_trylock(&peer->request_lock))
		return -EBUSY;

	spin_lock_irqsave(&peer->state_lock, flags);
	if (peer->state == UKE_PEER_REMOVED) {
		result = -ENODEV;
		goto unlock_state;
	}
	if (peer->state != UKE_PEER_IDLE) {
		result = -EAGAIN;
		goto unlock_state;
	}
	reinit_completion(&peer->reply);
	peer->state = UKE_PEER_WAITING;
	spin_unlock_irqrestore(&peer->state_lock, flags);

	ret = pmic_pdcharger_ulog_request(pg);
	if (!ret)
		waited = wait_for_completion_interruptible_timeout(&peer->reply,
					msecs_to_jiffies(UKE_PEER_REPLY_TIMEOUT_MS));

	spin_lock_irqsave(&peer->state_lock, flags);
	if (peer->state == UKE_PEER_REMOVED) {
		result = -ENODEV;
		goto unlock_state;
	}
	if (ret) {
		peer->state = UKE_PEER_IDLE;
		result = ret;
		goto unlock_state;
	}
	if (peer->state != UKE_PEER_READY) {
		peer->state = UKE_PEER_DRAINING;
		result = waited < 0 ? waited : -ETIMEDOUT;
		goto unlock_state;
	}

	summary = peer->summary;
	receipt = peer->receipt;
	if (summary.reply_nul && !summary.partial_line &&
	    summary.clock.records == summary.complete_lines &&
	    summary.clock.cmd6_records == summary.xiaomi_cmd6_records)
		peer->published_clock = summary.clock;
	else
		memset(&peer->published_clock, 0, sizeof(peer->published_clock));
	peer->clock_receipt = receipt;
	peer->state = UKE_PEER_IDLE;
	spin_unlock_irqrestore(&peer->state_lock, flags);

	result = sysfs_emit(buf,
		"schema=1 instance=%llu receipt=%llu payload_bytes=%zu reply_nul=%u partial_line=%u complete_lines=%u metadata_records=%u xiaomi_cmd6_records=%u\n",
		(unsigned long long)peer->instance, (unsigned long long)receipt,
		summary.payload_bytes, summary.reply_nul, summary.partial_line,
		summary.complete_lines, summary.metadata_records,
		summary.xiaomi_cmd6_records);
	goto unlock_request;

unlock_state:
	spin_unlock_irqrestore(&peer->state_lock, flags);
unlock_request:
	mutex_unlock(&peer->request_lock);
	return result;
}

static DEVICE_ATTR(uke_mifc_peer_log, 0400, uke_mifc_peer_log_show, NULL);

static ssize_t uke_mifc_peer_log_clock_show(struct device *dev,
					    struct device_attribute *attr, char *buf)
{
	struct pmic_pdcharger_ulog *pg = dev_get_drvdata(dev);
	struct uke_peer_log *peer = pg->peer;
	struct uke_peer_log_clock clock;
	unsigned long flags;
	u64 receipt;

	spin_lock_irqsave(&peer->state_lock, flags);
	if (peer->state == UKE_PEER_REMOVED) {
		spin_unlock_irqrestore(&peer->state_lock, flags);
		return -ENODEV;
	}
	clock = peer->published_clock;
	receipt = peer->clock_receipt;
	spin_unlock_irqrestore(&peer->state_lock, flags);
	if (!receipt)
		return -ENODATA;

	return sysfs_emit(buf,
		"schema=1 instance=%llu receipt=%llu radix=%u first=%llu last=%llu xiaomi_cmd6_records=%u cmd6_last=%llu\n",
		(unsigned long long)peer->instance, (unsigned long long)receipt,
		clock.radix, (unsigned long long)clock.first, (unsigned long long)clock.last,
		clock.cmd6_records, (unsigned long long)clock.cmd6_last);
}

static DEVICE_ATTR_ADMIN_RO(uke_mifc_peer_log_clock);

static struct attribute *uke_peer_log_attrs[] = {
	&dev_attr_uke_mifc_peer_log.attr,
	&dev_attr_uke_mifc_peer_log_clock.attr,
	NULL,
};

static const struct attribute_group uke_peer_log_group = { .attrs = uke_peer_log_attrs };

static void pmic_pdcharger_ulog_work(struct work_struct *work)
{
	struct pmic_pdcharger_ulog *pg = container_of(work, struct pmic_pdcharger_ulog,
						      ulog_work.work);
	int rc;

	rc = pmic_pdcharger_ulog_request(pg);
	if (rc) {
		dev_err(&pg->rpdev->dev, "Error requesting ulog, rc=%d\n", rc);
		return;
	}
}

static void pmic_pdcharger_ulog_handle_message(struct pmic_pdcharger_ulog *pg,
					       struct get_ulog_resp_msg *resp_msg,
					       size_t len)
{
	char *token, *buf = resp_msg->buf;

	if (len != sizeof(*resp_msg)) {
		dev_err(&pg->rpdev->dev, "Expected data length: %zu, received: %zu\n",
			sizeof(*resp_msg), len);
		return;
	}

	buf[MAX_ULOG_SIZE - 1] = '\0';

	do {
		token = strsep((char **)&buf, "\n");
		if (token && strlen(token))
			trace_pmic_pdcharger_ulog_msg(token);
	} while (token);
}

static int pmic_pdcharger_ulog_rpmsg_callback(struct rpmsg_device *rpdev, void *data,
					      int len, void *priv, u32 addr)
{
	struct pmic_pdcharger_ulog *pg = dev_get_drvdata(&rpdev->dev);
	const struct get_ulog_resp_msg *resp = data;
	u32 opcode;

	if (!pg)
		return -ENODEV;
	if (len < (int)sizeof(resp->hdr))
		return -EPROTO;

	opcode = get_unaligned_le32(&resp->hdr.opcode);
	if (pg->peer) {
		if (len != sizeof(*resp) || opcode != GET_CHG_ULOG_REQ ||
		    get_unaligned_le32(&resp->hdr.owner) != MSG_OWNER_CHG_ULOG ||
		    get_unaligned_le32(&resp->hdr.type) != MSG_TYPE_REQ_RESP)
			return -EPROTO;
		uke_peer_log_receive(pg->peer, resp->buf);
		return 0;
	}

	switch (opcode) {
	case GET_CHG_ULOG_REQ:
		schedule_delayed_work(&pg->ulog_work, msecs_to_jiffies(LOG_DEFAULT_TIME_MS));
		pmic_pdcharger_ulog_handle_message(pg, data, len);
		break;
	default:
		dev_err(&pg->rpdev->dev, "Unknown opcode %u\n", opcode);
		break;
	}

	return 0;
}

static int pmic_pdcharger_ulog_rpmsg_probe(struct rpmsg_device *rpdev)
{
	struct pmic_pdcharger_ulog *pg;
	struct device *dev = &rpdev->dev;

	pg = devm_kzalloc_obj(dev, *pg);
	if (!pg)
		return -ENOMEM;

	pg->rpdev = rpdev;
	if (of_machine_is_compatible("xiaomi,uke")) {
		pg->peer = devm_kzalloc(dev, sizeof(*pg->peer), GFP_KERNEL);
		if (!pg->peer)
			return -ENOMEM;
		mutex_init(&pg->peer->request_lock);
		spin_lock_init(&pg->peer->state_lock);
		init_completion(&pg->peer->reply);
		pg->peer->instance = atomic64_inc_return(&uke_peer_instance);
		dev_set_drvdata(dev, pg);
		return device_add_group(dev, &uke_peer_log_group);
	}

	INIT_DELAYED_WORK(&pg->ulog_work, pmic_pdcharger_ulog_work);

	dev_set_drvdata(dev, pg);

	pmic_pdcharger_ulog_request(pg);

	return 0;
}

static void pmic_pdcharger_ulog_rpmsg_remove(struct rpmsg_device *rpdev)
{
	struct pmic_pdcharger_ulog *pg = dev_get_drvdata(&rpdev->dev);
	struct uke_peer_log *peer = pg->peer;
	unsigned long flags;

	if (peer) {
		spin_lock_irqsave(&peer->state_lock, flags);
		peer->state = UKE_PEER_REMOVED;
		complete_all(&peer->reply);
		spin_unlock_irqrestore(&peer->state_lock, flags);
		device_remove_group(&rpdev->dev, &uke_peer_log_group);
		return;
	}

	disable_delayed_work_sync(&pg->ulog_work);
}

static const struct rpmsg_device_id pmic_pdcharger_ulog_rpmsg_id_match[] = {
	{ "PMIC_LOGS_ADSP_APPS" },
	{}
};
/*
 * No MODULE_DEVICE_TABLE intentionally: that's a debugging module, to be
 * loaded manually only.
 */

static struct rpmsg_driver pmic_pdcharger_ulog_rpmsg_driver = {
	.probe = pmic_pdcharger_ulog_rpmsg_probe,
	.remove = pmic_pdcharger_ulog_rpmsg_remove,
	.callback = pmic_pdcharger_ulog_rpmsg_callback,
	.id_table = pmic_pdcharger_ulog_rpmsg_id_match,
	.drv  = {
		.name  = "qcom_pmic_pdcharger_ulog_rpmsg",
	},
};

module_rpmsg_driver(pmic_pdcharger_ulog_rpmsg_driver);
MODULE_DESCRIPTION("Qualcomm PMIC ChargerPD ULOG driver");
MODULE_LICENSE("GPL");
