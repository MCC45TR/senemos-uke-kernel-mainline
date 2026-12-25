// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2023, Linaro Ltd
 */
#include <linux/auxiliary_bus.h>
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/power/uke-typec.h>
#include <linux/property.h>
#include <linux/soc/qcom/pdr.h>
#include <linux/usb/typec_altmode.h>
#include <linux/usb/typec_mux.h>
#include <linux/gpio/consumer.h>
#include <linux/soc/qcom/pmic_glink.h>
#include <linux/unaligned.h>
#include <linux/ktime.h>
#include "ucsi.h"

#define PMIC_GLINK_MAX_PORTS		3

#include "ucsi_glink_protocol.h"

#define MSG_TYPE_REQ_RESP               1
#define MSG_TYPE_NOTIFY                 2

#define UC_NOTIFY_RECEIVER_UCSI         0x0
#define UC_UCSI_READ_BUF_REQ            0x11
#define UC_UCSI_WRITE_BUF_REQ           0x12
#define UC_UCSI_USBC_NOTIFY_IND         0x13

struct ucsi_read_buf_req_msg {
	struct pmic_glink_hdr   hdr;
};

struct __packed ucsi_read_buf_resp_msg {
	struct pmic_glink_hdr   hdr;
	union {
		u8 v2_buf[UCSI_BUF_V2_SIZE];
		u8 v1_buf[UCSI_BUF_V1_SIZE];
	} buf;
	u32                     ret_code;
};

struct __packed ucsi_write_buf_req_msg {
	struct pmic_glink_hdr   hdr;
	union {
		u8 v2_buf[UCSI_BUF_V2_SIZE];
		u8 v1_buf[UCSI_BUF_V1_SIZE];
	} buf;
	u32                     reserved;
};

struct __packed ucsi_write_buf_resp_msg {
	struct pmic_glink_hdr   hdr;
	u32                     ret_code;
};

struct __packed ucsi_notify_ind_msg {
	struct pmic_glink_hdr   hdr;
	u32                     notification;
	u32                     receiver;
	u32                     reserved;
};

struct pmic_glink_ucsi {
	struct device *dev;

	struct gpio_desc *port_orientation[PMIC_GLINK_MAX_PORTS];

	struct pmic_glink_client *client;

	struct ucsi *ucsi;
	struct completion response;
	struct mutex lock;	/* protects concurrent access to PMIC Glink interface */

	struct work_struct notify_work;
	struct work_struct register_work;
	spinlock_t state_lock;
	bool ucsi_registered;
	bool pd_running;
	bool stopping;
	bool quarantined;
	u32 pending_opcode;
	int response_error;
	size_t response_len;
	u64 service_generation;
	u64 registered_generation;
	u64 instance_ns, request_ns, completed_ns, reply_ns, notification_ns;
	u64 request_generation;
	u32 request_opcode, firmware_error;
	int result_error;
	bool firmware_error_known;

	u8 read_buf[UCSI_BUF_V2_SIZE];
};

/* No transaction ID exists on the wire: a timeout poisons this instance. */
static int pmic_glink_ucsi_begin(struct pmic_glink_ucsi *ucsi, u32 opcode)
{
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	if (ucsi->stopping || !ucsi->pd_running)
		ret = -ENOTCONN;
	else if (ucsi->quarantined)
		ret = -EPIPE;
	else {
		reinit_completion(&ucsi->response);
		ucsi->pending_opcode = opcode;
		ucsi->response_error = -EINPROGRESS;
		ucsi->response_len = 0;
	}
	ucsi->request_ns = ktime_get_boottime_ns();
	ucsi->request_generation = ucsi->service_generation;
	ucsi->request_opcode = opcode;
	ucsi->completed_ns = ret ? ucsi->request_ns : 0;
	ucsi->reply_ns = 0;
	ucsi->firmware_error = 0;
	ucsi->firmware_error_known = false;
	ucsi->result_error = ret ?: -EINPROGRESS;
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
	return ret;
}

static int pmic_glink_ucsi_wait(struct pmic_glink_ucsi *ucsi, int send_error)
{
	unsigned long flags;
	unsigned long left = 0;
	int ret;

	if (!send_error)
		left = wait_for_completion_timeout(&ucsi->response, 5 * HZ);
	spin_lock_irqsave(&ucsi->state_lock, flags);
	ret = send_error ?: ucsi->response_error;
	if ((!send_error && !left) || ret == -EINPROGRESS)
		ret = -ETIMEDOUT;
	if (send_error || ret == -ETIMEDOUT || ret == -EPROTO)
		ucsi->quarantined = true;
	ucsi->result_error = ret;
	ucsi->completed_ns = ktime_get_boottime_ns();
	ucsi->pending_opcode = 0;
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
	return ret;
}

static int pmic_glink_ucsi_read(struct ucsi *__ucsi, unsigned int offset,
				void *val, size_t val_len)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(__ucsi);
	struct ucsi_read_buf_req_msg req = {};
	int ret;
	unsigned long flags;

	if (offset > sizeof(ucsi->read_buf) || val_len > sizeof(ucsi->read_buf) - offset)
		return -EINVAL;

	req.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_USBC);
	req.hdr.type = cpu_to_le32(MSG_TYPE_REQ_RESP);
	req.hdr.opcode = cpu_to_le32(UC_UCSI_READ_BUF_REQ);

	mutex_lock(&ucsi->lock);
	ret = pmic_glink_ucsi_begin(ucsi, UC_UCSI_READ_BUF_REQ);
	if (ret)
		goto out_unlock;

	ret = pmic_glink_send(ucsi->client, &req, sizeof(req));
	ret = pmic_glink_ucsi_wait(ucsi, ret);
	if (ret)
		goto out_unlock;
	spin_lock_irqsave(&ucsi->state_lock, flags);
	if (!ucsi->pd_running || ucsi->quarantined || ucsi->stopping)
		ret = -ENOTCONN;
	else if (offset > ucsi->response_len || val_len > ucsi->response_len - offset)
		ret = -EPROTO;
	else
		memcpy(val, &ucsi->read_buf[offset], val_len);
	spin_unlock_irqrestore(&ucsi->state_lock, flags);

out_unlock:
	mutex_unlock(&ucsi->lock);

	return ret;
}

static int pmic_glink_ucsi_read_version(struct ucsi *ucsi, u16 *version)
{
	return pmic_glink_ucsi_read(ucsi, UCSI_VERSION, version, sizeof(*version));
}

static int pmic_glink_ucsi_read_cci(struct ucsi *ucsi, u32 *cci)
{
	return pmic_glink_ucsi_read(ucsi, UCSI_CCI, cci, sizeof(*cci));
}

static int pmic_glink_ucsi_read_message_in(struct ucsi *ucsi, void *val, size_t val_len)
{
	return pmic_glink_ucsi_read(ucsi, UCSI_MESSAGE_IN, val, val_len);
}

static int pmic_glink_ucsi_locked_write(struct pmic_glink_ucsi *ucsi, unsigned int offset,
					const void *val, size_t val_len)
{
	struct ucsi_write_buf_req_msg req = {};
	size_t req_len, buf_len;
	int ret;
	u8 *buf;

	req.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_USBC);
	req.hdr.type = cpu_to_le32(MSG_TYPE_REQ_RESP);
	req.hdr.opcode = cpu_to_le32(UC_UCSI_WRITE_BUF_REQ);

	if (ucsi->ucsi->version >= UCSI_VERSION_2_0) {
		buf_len = UCSI_BUF_V2_SIZE;
		buf = req.buf.v2_buf;
	} else if (ucsi->ucsi->version) {
		buf_len = UCSI_BUF_V1_SIZE;
		buf = req.buf.v1_buf;
	} else {
		dev_err(ucsi->dev, "UCSI version unknown\n");
		return -EINVAL;
	}
	req_len = sizeof(struct pmic_glink_hdr) + buf_len + sizeof(u32);

	if (offset > buf_len || val_len > buf_len - offset)
		return -EINVAL;

	memcpy(&buf[offset], val, val_len);

	ret = pmic_glink_ucsi_begin(ucsi, UC_UCSI_WRITE_BUF_REQ);
	if (ret)
		return ret;

	ret = pmic_glink_send(ucsi->client, &req, req_len);
	return pmic_glink_ucsi_wait(ucsi, ret);
}

static int pmic_glink_ucsi_async_control(struct ucsi *__ucsi, u64 command)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(__ucsi);
	int ret;

	mutex_lock(&ucsi->lock);
	ret = pmic_glink_ucsi_locked_write(ucsi, UCSI_CONTROL, &command, sizeof(command));
	mutex_unlock(&ucsi->lock);

	return ret;
}

static bool pmic_glink_ucsi_use_uke_cc(struct ucsi_connector *con)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(con->ucsi);

	return IS_REACHABLE(CONFIG_BATTERY_QCOM_BATTMGR) &&
	       IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) &&
	       con->num == 1 && con->ucsi->version < UCSI_VERSION_2_0 &&
	       !ucsi->port_orientation[0] &&
	       of_machine_is_compatible("xiaomi,uke") &&
	       of_machine_is_compatible("qcom,sm7675") &&
	       of_device_is_compatible(ucsi->dev->parent->of_node,
				       "xiaomi,uke-typec-pmic-glink");
}

static void pmic_glink_ucsi_update_connector(struct ucsi_connector *con)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(con->ucsi);

	if (pmic_glink_ucsi_use_uke_cc(con)) {
		con->typec_cap.orientation_aware = true;
		return;
	}
	if (!con->num || con->num > PMIC_GLINK_MAX_PORTS ||
	    !ucsi->port_orientation[con->num - 1])
		return;

	con->typec_cap.orientation_aware = true;
}

static int pmic_glink_ucsi_prepare_uke_cc(struct ucsi_connector *con)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(con->ucsi);
	unsigned int attempt, partner_type;
	u32 cc;
	int ret;

	if (!UCSI_CONSTAT(con, PARTNER_FLAG_USB) ||
	    (con->partner && !(UCSI_CONSTAT(con, CHANGE) & UCSI_CONSTAT_CONNECT_CHANGE)))
		return 0;
	partner_type = UCSI_CONSTAT(con, PARTNER_TYPE);
	if (partner_type == UCSI_CONSTAT_PARTNER_TYPE_AUDIO ||
	    partner_type == UCSI_CONSTAT_PARTNER_TYPE_DEBUG)
		return 0;

	/* Connector status can arrive before the fitted CC service settles. */
	for (attempt = 0; attempt < 5; attempt++) {
		ret = qcom_battmgr_uke_read_cc_orientation(ucsi->dev->parent, &cc);
		if (!ret && cc)
			break;
		if (ret && ret != -EAGAIN)
			return ret;
		if (attempt != 4)
			fsleep(20000);
	}
	if (attempt == 5)
		return -EAGAIN;

	ret = typec_set_orientation(con->port, cc == 1 ? TYPEC_ORIENTATION_NORMAL :
						       TYPEC_ORIENTATION_REVERSE);
	if (ret || con->partner || UCSI_CONSTAT(con, PARTNER_FLAG_ALT_MODE))
		return ret;
	/* Registration starts the first data role without a partner-change callback. */
	return typec_set_mode(con->port, TYPEC_STATE_USB);
}

static void pmic_glink_ucsi_connector_status(struct ucsi_connector *con)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(con->ucsi);
	int orientation, ret;

	if (!UCSI_CONSTAT(con, CONNECTED)) {
		typec_set_orientation(con->port, TYPEC_ORIENTATION_NONE);
		return;
	}

	if (pmic_glink_ucsi_use_uke_cc(con)) {
		ret = pmic_glink_ucsi_prepare_uke_cc(con);
		if (ret)
			dev_dbg(ucsi->dev, "connector %u CC preparation failed: %d\n", con->num, ret);
		return;
	}

	if (!con->num || con->num > PMIC_GLINK_MAX_PORTS ||
	    !ucsi->port_orientation[con->num - 1])
		return;

	orientation = gpiod_get_value_cansleep(ucsi->port_orientation[con->num - 1]);
	if (orientation >= 0) {
		typec_set_orientation(con->port,
				      orientation ?
				      TYPEC_ORIENTATION_REVERSE :
				      TYPEC_ORIENTATION_NORMAL);
	}
}

/* Transport loss is visible before the asynchronous unregister worker. */
static bool pmic_glink_ucsi_contract_online(struct ucsi *__ucsi)
{
	struct pmic_glink_ucsi *ucsi = ucsi_get_drvdata(__ucsi);
	unsigned long flags;
	bool online;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	online = ucsi->pd_running && !ucsi->stopping && !ucsi->quarantined;
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
	return online;
}

static int pmic_glink_ucsi_mifc_ready(struct ucsi_connector *con,
				      struct uke_mifc_attachment *attachment)
{
	if (con->num != 1)
		return -EOPNOTSUPP;

	return qcom_battmgr_uke_mifc_ready(con->ucsi->dev->parent, attachment);
}

static const struct ucsi_operations pmic_glink_ucsi_ops = {
	.read_version = pmic_glink_ucsi_read_version,
	.read_cci = pmic_glink_ucsi_read_cci,
	.poll_cci = pmic_glink_ucsi_read_cci,
	.read_message_in = pmic_glink_ucsi_read_message_in,
	.sync_control = ucsi_sync_control_common,
	.async_control = pmic_glink_ucsi_async_control,
	.update_connector = pmic_glink_ucsi_update_connector,
	.connector_status = pmic_glink_ucsi_connector_status,
	.mifc_ready = pmic_glink_ucsi_mifc_ready,
	.contract_online = pmic_glink_ucsi_contract_online,
};

static void pmic_glink_ucsi_ack(struct pmic_glink_ucsi *ucsi, u32 opcode,
                               const void *data, size_t len)
{
	const u8 *payload = (const u8 *)data + sizeof(struct pmic_glink_hdr);
	u32 fw_error = 0;
	unsigned long flags;
	size_t buffer_len = 0;
	int ret;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	if (ucsi->stopping || !ucsi->pd_running || ucsi->quarantined ||
	    ucsi->pending_opcode != opcode || ucsi->response_error != -EINPROGRESS)
		goto unlock;
	if (opcode == UC_UCSI_READ_BUF_REQ) {
		ret = ucsi_glink_decode_read(payload, len - sizeof(struct pmic_glink_hdr),
					    READ_ONCE(ucsi->ucsi->version), &buffer_len, &fw_error);
		if (!ret) {
			memcpy(ucsi->read_buf, payload, buffer_len);
			ucsi->response_len = buffer_len;
		}
	} else {
		ret = ucsi_glink_decode_write(payload, len - sizeof(struct pmic_glink_hdr),
					     &fw_error);
	}
	ucsi->response_error = ret;
	ucsi->reply_ns = ktime_get_boottime_ns();
	ucsi->firmware_error = fw_error;
	ucsi->firmware_error_known = !ret || ret == -EREMOTEIO;
	if (fw_error)
		dev_err_ratelimited(ucsi->dev, "UCSI firmware returned %#x for %#x\n", fw_error, opcode);
	complete(&ucsi->response);
unlock:
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
}

static void pmic_glink_ucsi_notify(struct work_struct *work)
{
	struct pmic_glink_ucsi *ucsi = container_of(work, struct pmic_glink_ucsi, notify_work);
	u32 cci;
	int ret;

	ret = pmic_glink_ucsi_read(ucsi->ucsi, UCSI_CCI, &cci, sizeof(cci));
	if (ret) {
		dev_err(ucsi->dev, "failed to read CCI on notification\n");
		return;
	}

	ucsi_notify_common(ucsi->ucsi, cci);
}

static void pmic_glink_ucsi_register(struct work_struct *work)
{
	struct pmic_glink_ucsi *ucsi = container_of(work, struct pmic_glink_ucsi, register_work);
	unsigned long flags;
	u64 generation;
	bool online;
	int ret;

	for (;;) {
		spin_lock_irqsave(&ucsi->state_lock, flags);
		generation = ucsi->service_generation;
		online = ucsi->pd_running && !ucsi->stopping && !ucsi->quarantined;
		spin_unlock_irqrestore(&ucsi->state_lock, flags);
		if (ucsi->ucsi_registered &&
		    (!online || generation != ucsi->registered_generation)) {
			ucsi_unregister(ucsi->ucsi);
			ucsi->ucsi_registered = false;
		}
		if (!ucsi->ucsi_registered && online) {
			ret = ucsi_register(ucsi->ucsi);
			if (ret) {
				dev_err(ucsi->dev, "UCSI registration failed: %d\n", ret);
				return;
			}
			ucsi->registered_generation = generation;
			ucsi->ucsi_registered = true;
		}
		spin_lock_irqsave(&ucsi->state_lock, flags);
		online = generation == ucsi->service_generation;
		spin_unlock_irqrestore(&ucsi->state_lock, flags);
		if (online)
			return;
	}
}

static void pmic_glink_ucsi_callback(const void *data, size_t len, void *priv)
{
	struct pmic_glink_ucsi *ucsi = priv;
	const struct pmic_glink_hdr *hdr = data;
	const struct ucsi_notify_ind_msg *notify = data;
	unsigned long flags;
	u32 opcode, type;

	if (len < sizeof(*hdr) || le32_to_cpu(hdr->owner) != PMIC_GLINK_OWNER_USBC)
		return;
	opcode = le32_to_cpu(hdr->opcode);
	type = le32_to_cpu(hdr->type);
	switch (opcode) {
	case UC_UCSI_READ_BUF_REQ:
	case UC_UCSI_WRITE_BUF_REQ:
		if (type != MSG_TYPE_REQ_RESP)
			return;
		pmic_glink_ucsi_ack(ucsi, opcode, data, len);
		break;
	case UC_UCSI_USBC_NOTIFY_IND:
		/* Uke firmware sends asynchronous completion as type 2. */
		if ((type != MSG_TYPE_REQ_RESP && type != MSG_TYPE_NOTIFY) ||
		    len != sizeof(*notify) ||
		    le32_to_cpu(notify->receiver) != UC_NOTIFY_RECEIVER_UCSI)
			return;
		spin_lock_irqsave(&ucsi->state_lock, flags);
		if (ucsi->pd_running && !ucsi->stopping && !ucsi->quarantined) {
			ucsi->notification_ns = ktime_get_boottime_ns();
			schedule_work(&ucsi->notify_work);
		}
		spin_unlock_irqrestore(&ucsi->state_lock, flags);
		break;
	}
}

static void pmic_glink_ucsi_pdr_notify(void *priv, int state)
{
	struct pmic_glink_ucsi *ucsi = priv;
	bool online = state == SERVREG_SERVICE_STATE_UP;
	unsigned long flags;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	if (!ucsi->stopping) {
		if (ucsi->pd_running != online)
			ucsi->service_generation++;
		if (!online && ucsi->pd_running) {
			/* No documented drain handshake; require a new boot session. */
			ucsi->quarantined = true;
			ucsi->response_error = -ECONNRESET;
			ucsi->pending_opcode = 0;
			complete_all(&ucsi->response);
		}
		ucsi->pd_running = online;
		schedule_work(&ucsi->register_work);
	}
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
}

static void pmic_glink_ucsi_stop(struct pmic_glink_ucsi *ucsi)
{
	unsigned long flags;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	ucsi->stopping = true;
	ucsi->response_error = -ESHUTDOWN;
	ucsi->pending_opcode = 0;
	complete_all(&ucsi->response);
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
	/* Neither work item is cancelled while holding its transaction mutex. */
	disable_work_sync(&ucsi->notify_work);
	disable_work_sync(&ucsi->register_work);
	if (ucsi->ucsi_registered) {
		ucsi_unregister(ucsi->ucsi);
		ucsi->ucsi_registered = false;
	}
}

static void pmic_glink_ucsi_destroy(void *data)
{
	struct pmic_glink_ucsi *ucsi = data;

	pmic_glink_ucsi_stop(ucsi);
	ucsi_destroy(ucsi->ucsi);
}

static unsigned long quirk_sc8180x = UCSI_NO_PARTNER_PDOS;
static unsigned long quirk_sc8280xp = UCSI_NO_PARTNER_PDOS | UCSI_DELAY_DEVICE_PDOS;
static unsigned long quirk_sm8450 = UCSI_DELAY_DEVICE_PDOS;
static unsigned long quirk_x1e80100 = UCSI_DELAY_DEVICE_PDOS | UCSI_USB4_IMPLIES_USB;

static const struct of_device_id pmic_glink_ucsi_of_quirks[] = {
	{ .compatible = "qcom,glymur-pmic-glink", .data = &quirk_sm8450, },
	{ .compatible = "qcom,kaanapali-pmic-glink", .data = &quirk_sm8450, },
	{ .compatible = "qcom,qcm6490-pmic-glink", .data = &quirk_sc8280xp, },
	{ .compatible = "qcom,sc8180x-pmic-glink", .data = &quirk_sc8180x, },
	{ .compatible = "qcom,sc8280xp-pmic-glink", .data = &quirk_sc8280xp, },
	{ .compatible = "qcom,sm8350-pmic-glink", .data = &quirk_sc8180x, },
	{ .compatible = "qcom,sm8450-pmic-glink", .data = &quirk_sm8450, },
	{ .compatible = "qcom,sm8550-pmic-glink", .data = &quirk_sm8450, },
	{ .compatible = "qcom,x1e80100-pmic-glink", .data = &quirk_x1e80100, },
	{}
};

static int pmic_glink_ucsi_probe(struct auxiliary_device *adev,
				 const struct auxiliary_device_id *id)
{
	struct pmic_glink_ucsi *ucsi;
	struct device *dev = &adev->dev;
	const struct of_device_id *match;
	int ret;

	ucsi = devm_kzalloc_obj(dev, *ucsi);
	if (!ucsi)
		return -ENOMEM;

	ucsi->dev = dev;
	dev_set_drvdata(dev, ucsi);

	INIT_WORK(&ucsi->notify_work, pmic_glink_ucsi_notify);
	INIT_WORK(&ucsi->register_work, pmic_glink_ucsi_register);
	init_completion(&ucsi->response);
	spin_lock_init(&ucsi->state_lock);
	mutex_init(&ucsi->lock);
	ucsi->instance_ns = ktime_get_boottime_ns();

	ucsi->ucsi = ucsi_create(dev, &pmic_glink_ucsi_ops);
	if (IS_ERR(ucsi->ucsi))
		return PTR_ERR(ucsi->ucsi);

	/* Make sure we destroy *after* pmic_glink unregister */
	ret = devm_add_action_or_reset(dev, pmic_glink_ucsi_destroy, ucsi);
	if (ret)
		return ret;

	match = of_match_device(pmic_glink_ucsi_of_quirks, dev->parent);
	if (match)
		ucsi->ucsi->quirks = *(unsigned long *)match->data;

	if (of_machine_is_compatible("xiaomi,uke") &&
	    of_machine_is_compatible("qcom,sm7675") &&
	    of_device_is_compatible(dev->parent->of_node, "xiaomi,uke-typec-pmic-glink"))
		ucsi->ucsi->quirks |= UCSI_UKE_MIPPS;

	ucsi_set_drvdata(ucsi->ucsi, ucsi);

	device_for_each_child_node_scoped(dev, fwnode) {
		struct gpio_desc *desc;
		u32 port;

		ret = fwnode_property_read_u32(fwnode, "reg", &port);
		if (ret < 0) {
			dev_err(dev, "missing reg property of %pOFn\n", fwnode);
			return ret;
		}

		if (port >= PMIC_GLINK_MAX_PORTS) {
			dev_warn(dev, "invalid connector number, ignoring\n");
			continue;
		}

		desc = devm_gpiod_get_index_optional(&adev->dev, "orientation", port, GPIOD_IN);

		/* If GPIO isn't found, continue */
		if (!desc)
			continue;

		if (IS_ERR(desc))
			return dev_err_probe(dev, PTR_ERR(desc),
					     "unable to acquire orientation gpio\n");

		ucsi->port_orientation[port] = desc;
	}

	ucsi->client = devm_pmic_glink_client_alloc(dev, PMIC_GLINK_OWNER_USBC,
						    pmic_glink_ucsi_callback,
						    pmic_glink_ucsi_pdr_notify,
						    ucsi);
	if (IS_ERR(ucsi->client))
		return PTR_ERR(ucsi->client);

	pmic_glink_client_register(ucsi->client);

	return 0;
}

static void pmic_glink_ucsi_remove(struct auxiliary_device *adev)
{
	struct pmic_glink_ucsi *ucsi = dev_get_drvdata(&adev->dev);

	pmic_glink_ucsi_stop(ucsi);
}

static const struct auxiliary_device_id pmic_glink_ucsi_id_table[] = {
	{ .name = "pmic_glink.ucsi", },
	{},
};
MODULE_DEVICE_TABLE(auxiliary, pmic_glink_ucsi_id_table);

/* Cached transport events only: this read neither sends GLINK nor resets PPM. */
static ssize_t uke_transport_state_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct pmic_glink_ucsi *ucsi = dev_get_drvdata(dev);
	unsigned long flags;
	ssize_t bytes;

	spin_lock_irqsave(&ucsi->state_lock, flags);
	bytes = sysfs_emit(buf,
		"version=1 instance_boottime_ns=%llu observed_boottime_ns=%llu service_generation=%llu online=%u stopping=%u quarantined=%u pending_opcode=%u request_opcode=%u request_generation=%llu request_boottime_ns=%llu completed_boottime_ns=%llu result_errno=%d reply_boottime_ns=%llu firmware_error_known=%u firmware_error=%u notification_boottime_ns=%llu\n",
		ucsi->instance_ns, ktime_get_boottime_ns(), ucsi->service_generation,
		ucsi->pd_running, ucsi->stopping, ucsi->quarantined, ucsi->pending_opcode,
		ucsi->request_opcode, ucsi->request_generation, ucsi->request_ns,
		ucsi->completed_ns, ucsi->result_error, ucsi->reply_ns,
		ucsi->firmware_error_known, ucsi->firmware_error, ucsi->notification_ns);
	spin_unlock_irqrestore(&ucsi->state_lock, flags);
	return bytes;
}
static DEVICE_ATTR_RO(uke_transport_state);
static struct attribute *pmic_glink_ucsi_attrs[] = {
	&dev_attr_uke_transport_state.attr, NULL,
};
ATTRIBUTE_GROUPS(pmic_glink_ucsi);

static struct auxiliary_driver pmic_glink_ucsi_driver = {
	.name = "pmic_glink_ucsi",
	.probe = pmic_glink_ucsi_probe,
	.remove = pmic_glink_ucsi_remove,
	.id_table = pmic_glink_ucsi_id_table,
	.driver = { .dev_groups = pmic_glink_ucsi_groups },
};

module_auxiliary_driver(pmic_glink_ucsi_driver);

MODULE_DESCRIPTION("Qualcomm PMIC GLINK UCSI driver");
MODULE_LICENSE("GPL");
