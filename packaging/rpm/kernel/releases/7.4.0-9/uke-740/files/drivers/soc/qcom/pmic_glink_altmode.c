// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Linaro Ltd
 */
#include <linux/auxiliary_bus.h>
#include <linux/bitfield.h>
#include <linux/cleanup.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/mutex.h>
#include <linux/property.h>
#include <linux/sched.h>
#include <linux/workqueue.h>
#include <linux/soc/qcom/pdr.h>
#include <drm/bridge/aux-bridge.h>

#include <linux/usb/pd.h>
#include <linux/usb/typec_altmode.h>
#include <linux/usb/typec_dp.h>
#include <linux/usb/typec_mux.h>
#include <linux/usb/typec_retimer.h>
#include <linux/usb/typec_tbt.h>

#include <linux/soc/qcom/pmic_glink.h>

#define PMIC_GLINK_MAX_PORTS	3

#define USBC_SC8180X_NOTIFY_IND	0x13
#define USBC_CMD_WRITE_REQ      0x15
#define USBC_NOTIFY_IND		0x16

#define ALTMODE_PAN_EN		0x10
#define ALTMODE_PAN_ACK		0x11

struct usbc_write_req {
	struct pmic_glink_hdr   hdr;
	__le32 cmd;
	__le32 arg;
	__le32 reserved;
};

struct usbc_sc8280x_dp_data {
	u8 pin_assignment : 6;
	u8 hpd_state : 1;
	u8 hpd_irq : 1;
	u8 res[7];
};

/* Used for both TBT and USB4 notifications */
struct usbc_sc8280x_tbt_data {
	u8 usb_speed : 3;
	u8 cable_type : 3;
	/* This field is NOP on USB4, all cables support rounded rates by spec */
	u8 rounded_cable : 1;
	u8 power_limited : 1;
	u8 res[7];
};

struct usbc_notify {
	struct pmic_glink_hdr hdr;
	u8 port_idx;
	u8 orientation;
	u8 mux_ctrl;
#define MUX_CTRL_STATE_NO_CONN			0
#define MUX_CTRL_STATE_USB3_ONLY		1
#define MUX_CTRL_STATE_DP4LN			2
#define MUX_CTRL_STATE_USB3_DP			3
#define MUX_CTRL_STATE_TUNNELING		4

	u8 res;
	__le16 vid;
	__le16 svid;
	union usbc_sc8280x_extended_data {
		struct usbc_sc8280x_dp_data dp;
		struct usbc_sc8280x_tbt_data tbt;
	} extended_data;
	u32 reserved;
};

struct usbc_sc8180x_notify {
	struct pmic_glink_hdr hdr;
	__le32 notification;
	__le32 reserved[2];
};

enum pmic_glink_altmode_pin_assignment {
	DPAM_HPD_OUT,
	DPAM_HPD_A,
	DPAM_HPD_B,
	DPAM_HPD_C,
	DPAM_HPD_D,
	DPAM_HPD_E,
	DPAM_HPD_F,
};

struct pmic_glink_altmode;

#define ALTMODE_EVENT_COUNT 32
#define UKE_ALTMODE_ROUTE_RETRY_MS 100
#define UKE_ALTMODE_ROUTE_RETRIES 10
/* DP post-disable can wait five seconds for audio before releasing the PHY. */
#define UKE_ALTMODE_DETACH_RETRIES 5
#define UKE_ALTMODE_DETACH_RETRY_MS 1000
struct pmic_glink_altmode_event {
	u64 generation;
	enum typec_orientation orientation;
	u16 svid;
	u8 mode, hpd_state, hpd_irq, mux_ctrl;
	struct usbc_sc8280x_tbt_data tbt_data;
	unsigned int acknowledgements;
};

struct pmic_glink_altmode_fifo {
	struct pmic_glink_altmode_event events[ALTMODE_EVENT_COUNT];
	unsigned int head, count;
};

struct pmic_glink_altmode_port {
	struct pmic_glink_altmode *altmode;
	unsigned int index;

	struct typec_switch *typec_switch;
	struct typec_mux *typec_mux;
	struct typec_mux_state state;
	struct typec_retimer *typec_retimer;
	struct typec_retimer_state retimer_state;
	struct typec_altmode dp_alt;
	struct typec_altmode tbt_alt;

	struct work_struct ack_work;
	struct delayed_work work;
	struct pmic_glink_altmode_fifo received;
	struct pmic_glink_altmode_fifo acknowledged;
	bool resync_pending;
	struct pmic_glink_altmode_event route_retry;
	unsigned int route_retries;

	struct auxiliary_device *bridge;
	enum drm_connector_status hpd_status;

	enum typec_orientation orientation;
	u16 svid;
	struct usbc_sc8280x_tbt_data tbt_data;
	u8 dp_data;
	u8 mode;
	u8 hpd_state;
	u8 hpd_irq;
	u8 mux_ctrl;
	bool retimer_dp_valid;
	u8 retimer_dp_mode;
	bool retimer_dp_hpd_state;
	enum typec_orientation retimer_dp_orientation;
};

#define work_to_altmode(w) container_of((w), struct pmic_glink_altmode, enable_work)

struct pmic_glink_altmode {
	struct device *dev;
	bool uke;

	unsigned int owner_id;

	/* To synchronize WRITE_REQ acks */
	struct mutex lock;

	spinlock_t event_lock;
	bool online, stopping, quarantined, pending;
	int request_error;
	u64 generation;
	struct completion pan_ack;
	struct pmic_glink_client *client;

	struct work_struct enable_work;

	struct pmic_glink_altmode_port ports[PMIC_GLINK_MAX_PORTS];
};

static int pmic_glink_altmode_request(struct pmic_glink_altmode *altmode, u32 cmd, u32 arg)
{
	struct usbc_write_req req = {};
	unsigned long flags;
	int ret;

	guard(mutex)(&altmode->lock);
	spin_lock_irqsave(&altmode->event_lock, flags);
	if (!altmode->online || altmode->stopping || altmode->quarantined) {
		spin_unlock_irqrestore(&altmode->event_lock, flags);
		return -ENOTCONN;
	}
	reinit_completion(&altmode->pan_ack);
	altmode->pending = true;
	altmode->request_error = -EINPROGRESS;
	spin_unlock_irqrestore(&altmode->event_lock, flags);
	req.hdr.owner = cpu_to_le32(altmode->owner_id);
	req.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP);
	req.hdr.opcode = cpu_to_le32(USBC_CMD_WRITE_REQ);
	req.cmd = cpu_to_le32(cmd);
	req.arg = cpu_to_le32(arg);
	ret = pmic_glink_send(altmode->client, &req, sizeof(req));
	if (!ret)
		wait_for_completion_timeout(&altmode->pan_ack, 5 * HZ);
	spin_lock_irqsave(&altmode->event_lock, flags);
	/* An ACK may have cleared pending while the waiter took this lock. */
	if (!ret)
		ret = altmode->pending ? -ETIMEDOUT : altmode->request_error;
	if (ret) {
		/* A local generation cannot disambiguate a late wire ACK. */
		altmode->quarantined = true;
	}
	altmode->pending = false;
	spin_unlock_irqrestore(&altmode->event_lock, flags);
	if (ret)
		dev_err_ratelimited(altmode->dev, "PAN request %#x failed: %d; channel quarantined\n", cmd, ret);
	return ret;
}

static void pmic_glink_altmode_route_error(struct pmic_glink_altmode *altmode,
					 const char *stage, int ret)
{
	if (altmode->uke && ret == -EBUSY)
		dev_dbg(altmode->dev, "%s still busy\n", stage);
	else
		dev_err(altmode->dev, "%s failed: %d\n", stage, ret);
}

static int pmic_glink_altmode_enable_dp(struct pmic_glink_altmode *altmode,
					 struct pmic_glink_altmode_port *port,
					 u8 mode, bool hpd_state,
					 bool hpd_irq)
{
	struct typec_displayport_data dp_data = {};
	int ret;

	dp_data.status = DP_STATUS_ENABLED;
	if (hpd_state)
		dp_data.status |= DP_STATUS_HPD_STATE;
	if (hpd_irq)
		dp_data.status |= DP_STATUS_IRQ_HPD;
	dp_data.conf = DP_CONF_SET_PIN_ASSIGN(BIT(mode));

	port->state.alt = &port->dp_alt;
	port->state.data = &dp_data;
	port->state.mode = TYPEC_MODAL_STATE(mode);

	ret = typec_mux_set(port->typec_mux, &port->state);
	if (ret) {
		port->retimer_dp_valid = false;
		pmic_glink_altmode_route_error(altmode, "DP mux", ret);
		return ret;
	}

	port->retimer_state.alt = &port->dp_alt;
	port->retimer_state.data = &dp_data;
	port->retimer_state.mode = TYPEC_MODAL_STATE(mode);
	if (hpd_irq && port->retimer_dp_valid && port->retimer_dp_mode == mode &&
	    port->retimer_dp_hpd_state == hpd_state &&
	    port->retimer_dp_orientation == port->orientation)
		return 0;

	ret = typec_retimer_set(port->typec_retimer, &port->retimer_state);
	if (ret) {
		port->retimer_dp_valid = false;
		pmic_glink_altmode_route_error(altmode, "DP retimer", ret);
		return ret;
	}
	port->retimer_dp_valid = true;
	port->retimer_dp_mode = mode;
	port->retimer_dp_hpd_state = hpd_state;
	port->retimer_dp_orientation = port->orientation;
	return 0;
}

static int pmic_glink_altmode_enable_tbt(struct pmic_glink_altmode *altmode,
					  struct pmic_glink_altmode_port *port)
{
	struct usbc_sc8280x_tbt_data *tbt = &port->tbt_data;
	struct typec_thunderbolt_data tbt_data = {};
	u32 cable_speed;
	int ret;
	port->retimer_dp_valid = false;

	/* Device Discover Mode VDO */
	tbt_data.device_mode = TBT_MODE;
	tbt_data.device_mode |= TBT_SET_ADAPTER(TBT_ADAPTER_TBT3);

	/* Cable Discover Mode VDO */
	tbt_data.cable_mode = TBT_MODE;

	if (tbt->usb_speed == 0) {
		cable_speed = TBT_CABLE_USB3_PASSIVE;
	} else if (tbt->usb_speed == 1) {
		cable_speed = TBT_CABLE_10_AND_20GBPS;
	} else {
		dev_err(altmode->dev,
			"Got illegal TBT3 cable speed value (%u), falling back to passive\n",
			tbt->usb_speed);
		cable_speed = TBT_CABLE_USB3_PASSIVE;
	}
	tbt_data.cable_mode |= TBT_SET_CABLE_SPEED(cable_speed);

	if (tbt->cable_type) {
		tbt_data.cable_mode |= TBT_CABLE_ACTIVE_PASSIVE;
		tbt_data.cable_mode |= TBT_SET_CABLE_ROUNDED(tbt->rounded_cable);
	}

	/* Enter Mode VDO */
	tbt_data.enter_vdo |= TBT_MODE;
	tbt_data.enter_vdo |= TBT_ENTER_MODE_CABLE_SPEED(cable_speed);

	if (tbt->cable_type) {
		tbt_data.enter_vdo |= TBT_CABLE_ACTIVE_PASSIVE;
		tbt_data.enter_vdo |= TBT_SET_CABLE_ROUNDED(tbt->rounded_cable);
	}

	port->state.alt = &port->tbt_alt;
	port->state.data = &tbt_data;
	port->state.mode = TYPEC_MODAL_STATE(port->mode);

	ret = typec_mux_set(port->typec_mux, &port->state);
	if (ret) {
		dev_err(altmode->dev, "failed to switch mux to USB: %d\n", ret);
		return ret;
	}

	port->retimer_state.alt = &port->tbt_alt;
	port->retimer_state.data = &tbt_data;
	port->retimer_state.mode = TYPEC_MODAL_STATE(port->mode);

	ret = typec_retimer_set(port->typec_retimer, &port->retimer_state);
	if (ret) {
		dev_err(altmode->dev, "failed to setup retimer to USB: %d\n", ret);
		return ret;
	}
	return 0;
}

static int pmic_glink_altmode_enable_usb4(struct pmic_glink_altmode *altmode,
					   struct pmic_glink_altmode_port *port)
{
	struct usbc_sc8280x_tbt_data *tbt = &port->tbt_data;
	struct enter_usb_data data = {};
	int ret;
	port->retimer_dp_valid = false;

	data.eudo = FIELD_PREP(EUDO_USB_MODE_MASK, EUDO_USB_MODE_USB4);

	if (tbt->usb_speed == 0) {
		data.eudo |= FIELD_PREP(EUDO_CABLE_SPEED_MASK, EUDO_CABLE_SPEED_USB4_GEN2);
	} else if (tbt->usb_speed == 1) {
		data.eudo |= FIELD_PREP(EUDO_CABLE_SPEED_MASK, EUDO_CABLE_SPEED_USB4_GEN3);
	} else {
		pr_err("Got illegal USB4 cable speed value (%u), falling back to G2\n",
		       tbt->usb_speed);
		data.eudo |= FIELD_PREP(EUDO_CABLE_SPEED_MASK, EUDO_CABLE_SPEED_USB4_GEN2);
	}

	data.eudo |= FIELD_PREP(EUDO_CABLE_TYPE_MASK, tbt->cable_type);

	port->state.alt = NULL;
	port->state.data = &data;
	port->state.mode = TYPEC_MODE_USB4;

	ret = typec_mux_set(port->typec_mux, &port->state);
	if (ret) {
		dev_err(altmode->dev, "failed to switch mux to USB: %d\n", ret);
		return ret;
	}

	port->retimer_state.alt = NULL;
	port->retimer_state.data = &data;
	port->retimer_state.mode = TYPEC_MODE_USB4;

	ret = typec_retimer_set(port->typec_retimer, &port->retimer_state);
	if (ret) {
		dev_err(altmode->dev, "failed to setup retimer to USB: %d\n", ret);
		return ret;
	}
	return 0;
}

static int pmic_glink_altmode_enable_usb(struct pmic_glink_altmode *altmode,
					  struct pmic_glink_altmode_port *port)
{
	int ret;
	port->retimer_dp_valid = false;

	port->state.alt = NULL;
	port->state.data = NULL;
	port->state.mode = TYPEC_STATE_USB;

	ret = typec_mux_set(port->typec_mux, &port->state);
	if (ret) {
		pmic_glink_altmode_route_error(altmode, "USB mux", ret);
		return ret;
	}

	port->retimer_state.alt = NULL;
	port->retimer_state.data = NULL;
	port->retimer_state.mode = TYPEC_STATE_USB;

	ret = typec_retimer_set(port->typec_retimer, &port->retimer_state);
	if (ret) {
		pmic_glink_altmode_route_error(altmode, "USB retimer", ret);
		return ret;
	}
	return 0;
}

static int pmic_glink_altmode_safe(struct pmic_glink_altmode *altmode,
				    struct pmic_glink_altmode_port *port)
{
	int ret;
	port->retimer_dp_valid = false;

	port->state.alt = NULL;
	port->state.data = NULL;
	port->state.mode = TYPEC_STATE_SAFE;

	ret = typec_mux_set(port->typec_mux, &port->state);
	if (ret) {
		pmic_glink_altmode_route_error(altmode, "safe mux", ret);
		return ret;
	}

	port->retimer_state.alt = NULL;
	port->retimer_state.data = NULL;
	port->retimer_state.mode = TYPEC_STATE_SAFE;

	ret = typec_retimer_set(port->typec_retimer, &port->retimer_state);
	if (ret) {
		pmic_glink_altmode_route_error(altmode, "safe retimer", ret);
		return ret;
	}
	return 0;
}

static void pmic_glink_altmode_hpd_notify(struct pmic_glink_altmode_port *port,
					enum drm_connector_status status, bool force)
{
	if (port->altmode->uke && !force && port->hpd_status == status)
		return;
	port->hpd_status = status;
	drm_aux_hpd_bridge_notify_extra(&port->bridge->dev, status,
		status == connector_status_connected && port->hpd_irq ?
		DRM_CONNECTOR_DP_IRQ_HPD : DRM_CONNECTOR_NO_EXTRA_STATUS);
}

static struct pmic_glink_altmode_event *
pmic_glink_altmode_fifo_tail(struct pmic_glink_altmode_fifo *fifo)
{
	if (!fifo->count)
		return NULL;

	return &fifo->events[(fifo->head + fifo->count - 1) % ALTMODE_EVENT_COUNT];
}

static void pmic_glink_altmode_fifo_push(struct pmic_glink_altmode_fifo *fifo,
					const struct pmic_glink_altmode_event *event)
{
	fifo->events[(fifo->head + fifo->count) % ALTMODE_EVENT_COUNT] = *event;
	fifo->count++;
}

static void pmic_glink_altmode_fifo_pop(struct pmic_glink_altmode_fifo *fifo)
{
	fifo->head = (fifo->head + 1) % ALTMODE_EVENT_COUNT;
	fifo->count--;
}

static bool pmic_glink_altmode_same_irq(const struct pmic_glink_altmode_event *a,
				       const struct pmic_glink_altmode_event *b)
{
	return a && a->svid == USB_TYPEC_DP_SID && b->svid == USB_TYPEC_DP_SID &&
	       a->hpd_state && b->hpd_state && a->hpd_irq && b->hpd_irq &&
	       a->mux_ctrl != MUX_CTRL_STATE_NO_CONN && a->mux_ctrl == b->mux_ctrl &&
	       a->orientation == b->orientation && a->mode == b->mode &&
	       a->generation == b->generation;
}

static void pmic_glink_altmode_queue_route(struct pmic_glink_altmode_port *port,
					  const struct pmic_glink_altmode_event *event)
{
	struct pmic_glink_altmode_fifo *fifo = &port->acknowledged;

	lockdep_assert_held(&port->altmode->event_lock);

	/* DP IRQ service bits are latched at the sink. Keep level changes ordered. */
	if (!port->resync_pending &&
	    pmic_glink_altmode_same_irq(pmic_glink_altmode_fifo_tail(fifo), event))
		return;

	if (port->resync_pending || fifo->count == ALTMODE_EVENT_COUNT) {
		/*
		 * All superseded events have been acknowledged on the wire.
		 * Drop the stale routes and tear down DRM before applying the
		 * latest confirmed route.
		 */
		fifo->head = fifo->count = 0;
		port->resync_pending = true;
	}
	pmic_glink_altmode_fifo_push(fifo, event);
	mod_delayed_work(system_freezable_wq, &port->work, 0);
}

static void pmic_glink_altmode_schedule_disconnect(struct pmic_glink_altmode *am)
{
	unsigned int i;

	lockdep_assert_held(&am->event_lock);

	for (i = 0; i < ARRAY_SIZE(am->ports); i++)
		if (am->ports[i].altmode)
			mod_delayed_work(system_freezable_wq, &am->ports[i].work, 0);
}

static void pmic_glink_altmode_ack_worker(struct work_struct *work)
{
	struct pmic_glink_altmode_port *port =
		container_of(work, struct pmic_glink_altmode_port, ack_work);
	struct pmic_glink_altmode *am = port->altmode;
	struct pmic_glink_altmode_fifo *fifo = &port->received;
	struct pmic_glink_altmode_event event;
	unsigned long flags;
	int ret;

	for (;;) {
		spin_lock_irqsave(&am->event_lock, flags);
		if (!am->online || am->stopping || am->quarantined || !fifo->count) {
			spin_unlock_irqrestore(&am->event_lock, flags);
			return;
		}
		event = fifo->events[fifo->head];
		spin_unlock_irqrestore(&am->event_lock, flags);

		/* Retimer, mux and DRM/AUX work must never hold up the wire ACKs. */
		ret = pmic_glink_altmode_request(am, ALTMODE_PAN_ACK, port->index);
		spin_lock_irqsave(&am->event_lock, flags);
		if (ret || !am->online || am->stopping || am->quarantined ||
		    event.generation != am->generation) {
			if (am->quarantined && !am->stopping)
				pmic_glink_altmode_schedule_disconnect(am);
			spin_unlock_irqrestore(&am->event_lock, flags);
			return;
		}
		if (!--fifo->events[fifo->head].acknowledgements)
			pmic_glink_altmode_fifo_pop(fifo);
		pmic_glink_altmode_queue_route(port, &event);
		spin_unlock_irqrestore(&am->event_lock, flags);
		cond_resched();
	}
}

static void pmic_glink_altmode_worker(struct work_struct *work)
{
	struct pmic_glink_altmode_port *port =
		container_of(to_delayed_work(work), struct pmic_glink_altmode_port, work);
	struct pmic_glink_altmode *am = port->altmode;
	struct pmic_glink_altmode_fifo *fifo = &port->acknowledged;
	struct pmic_glink_altmode_event event;
	unsigned long flags;
	bool valid, resync, route_changed, retrying, superseded, busy, retry;
	int ret;

	for (;;) {
		spin_lock_irqsave(&am->event_lock, flags);
		valid = am->online && !am->stopping && !am->quarantined;
		if (!valid) {
			port->received.head = port->received.count = 0;
			fifo->head = fifo->count = 0;
			port->resync_pending = false;
			port->route_retries = 0;
			spin_unlock_irqrestore(&am->event_lock, flags);
			pmic_glink_altmode_hpd_notify(port, connector_status_disconnected, true);
			port->hpd_status = connector_status_unknown;
			ret = pmic_glink_altmode_safe(am, port);
			if (ret)
				dev_err_ratelimited(am->dev, "port %u cleanup indeterminate: %d\n", port->index, ret);
			return;
		}
		retrying = !fifo->count;
		resync = port->resync_pending;
		if (retrying) {
			if (!port->route_retries || port->received.count || resync ||
			    port->route_retry.generation != am->generation) {
				port->route_retries = 0;
				spin_unlock_irqrestore(&am->event_lock, flags);
				return;
			}
			event = port->route_retry;
			port->route_retries--;
		} else {
			/* New firmware events supersede a deferred hardware route. */
			port->route_retries = 0;
			event = fifo->events[fifo->head];
			pmic_glink_altmode_fifo_pop(fifo);
			port->resync_pending = false;
		}
		valid = event.generation == am->generation;
		spin_unlock_irqrestore(&am->event_lock, flags);
		if (!valid)
			continue;
		if (resync)
			pmic_glink_altmode_hpd_notify(port, connector_status_disconnected, true);
		route_changed = port->orientation != event.orientation ||
			port->svid != event.svid || port->mode != event.mode ||
			port->mux_ctrl != event.mux_ctrl;
		port->orientation = event.orientation;
		port->svid = event.svid;
		port->mode = event.mode;
		port->hpd_state = event.hpd_state;
		port->hpd_irq = event.hpd_irq;
		port->mux_ctrl = event.mux_ctrl;
		port->tbt_data = event.tbt_data;
		dev_dbg(am->dev, "port %u event gen=%llu svid=%#x pin=%u mux=%u hpd=%u irq=%u\n",
			port->index, (unsigned long long)event.generation, event.svid,
			event.mode, event.mux_ctrl, event.hpd_state, event.hpd_irq);
		ret = typec_switch_set(port->typec_switch, event.orientation);
		if (!ret) {
			if (event.mux_ctrl == MUX_CTRL_STATE_NO_CONN)
				ret = pmic_glink_altmode_safe(am, port);
			else if (event.svid == USB_TYPEC_DP_SID)
				ret = pmic_glink_altmode_enable_dp(am, port, event.mode,
							 event.hpd_state, event.hpd_irq);
			else if (event.mux_ctrl == MUX_CTRL_STATE_TUNNELING)
				ret = event.svid == USB_TYPEC_TBT_SID ?
					pmic_glink_altmode_enable_tbt(am, port) :
					pmic_glink_altmode_enable_usb4(am, port);
			else if (event.mux_ctrl == MUX_CTRL_STATE_USB3_ONLY)
				ret = pmic_glink_altmode_enable_usb(am, port);
			else
				ret = -EPROTO;
		}
		spin_lock_irqsave(&am->event_lock, flags);
		valid = am->online && !am->stopping && !am->quarantined &&
			event.generation == am->generation;
		superseded = fifo->count || port->received.count || port->resync_pending;
		busy = am->uke && ret == -EBUSY && valid &&
			(event.mux_ctrl == MUX_CTRL_STATE_NO_CONN ||
			 event.mux_ctrl == MUX_CTRL_STATE_USB3_ONLY ||
			 event.svid == USB_TYPEC_DP_SID);
		retry = busy && !superseded && (!retrying || port->route_retries);
		if (retry) {
			unsigned int delay_ms = UKE_ALTMODE_ROUTE_RETRY_MS;

			/* HPD disconnect lets DRM release the previous DP PHY owner. */
			port->route_retry = event;
			if (!retrying)
				port->route_retries = UKE_ALTMODE_ROUTE_RETRIES;
			if (event.mux_ctrl == MUX_CTRL_STATE_NO_CONN) {
				if (!retrying)
					port->route_retries += UKE_ALTMODE_DETACH_RETRIES;
				else if (port->route_retries <= UKE_ALTMODE_DETACH_RETRIES)
					delay_ms = UKE_ALTMODE_DETACH_RETRY_MS;
			}
			mod_delayed_work(system_freezable_wq, &port->work,
					 msecs_to_jiffies(delay_ms));
		} else {
			port->route_retries = 0;
		}
		spin_unlock_irqrestore(&am->event_lock, flags);
		if (retrying && (!valid || superseded)) {
			if (valid && ret && !busy)
				dev_err_ratelimited(am->dev, "port %u superseded route failed: %d\n",
						    port->index, ret);
			continue;
		}
		if (!ret && valid)
			pmic_glink_altmode_hpd_notify(port,
				event.svid == USB_TYPEC_DP_SID && event.hpd_state &&
				event.mux_ctrl != MUX_CTRL_STATE_NO_CONN ?
				connector_status_connected : connector_status_disconnected,
				route_changed || event.hpd_irq);
		else
			pmic_glink_altmode_hpd_notify(port, connector_status_disconnected,
						     !valid || route_changed);
		if (retry)
			return;
		if (ret && !(busy && superseded))
			dev_err_ratelimited(am->dev, "port %u mux application failed: %d\n", port->index, ret);
	}
}

static void pmic_glink_altmode_queue(struct pmic_glink_altmode_port *port,
				   struct pmic_glink_altmode_event *event)
{
	struct pmic_glink_altmode *am = port->altmode;
	struct pmic_glink_altmode_fifo *fifo = &port->received;
	struct pmic_glink_altmode_event *tail;
	unsigned long flags;

	spin_lock_irqsave(&am->event_lock, flags);
	if (am->online && !am->stopping && !am->quarantined) {
		event->generation = am->generation;
		tail = pmic_glink_altmode_fifo_tail(fifo);
		if (pmic_glink_altmode_same_irq(tail, event) &&
		    tail->acknowledgements < UINT_MAX) {
			/* A shared snapshot still owes one wire ACK per notification. */
			tail->acknowledgements++;
		} else if (fifo->count == ALTMODE_EVENT_COUNT) {
			/* A genuinely lost wire obligation makes the channel ambiguous. */
			am->quarantined = true;
			am->request_error = -EOVERFLOW;
			am->pending = false;
			complete_all(&am->pan_ack);
			dev_err_ratelimited(am->dev, "PAN event queue overflow on port %u\n", port->index);
			pmic_glink_altmode_schedule_disconnect(am);
		} else {
			event->acknowledgements = 1;
			pmic_glink_altmode_fifo_push(fifo, event);
		}
		if (!am->quarantined)
			queue_work(system_freezable_wq, &port->ack_work);
	}
	spin_unlock_irqrestore(&am->event_lock, flags);
}

static enum typec_orientation pmic_glink_altmode_orientation(unsigned int orientation)
{
	if (orientation == 0)
		return TYPEC_ORIENTATION_NORMAL;
	else if (orientation == 1)
		return TYPEC_ORIENTATION_REVERSE;
	else
		return TYPEC_ORIENTATION_NONE;
}

#define SC8180X_PORT_MASK		0x000000ff
#define SC8180X_ORIENTATION_MASK	0x0000ff00
#define SC8180X_MUX_MASK		0x00ff0000
#define SC8180X_MODE_MASK		0x3f000000
#define SC8180X_HPD_STATE_MASK		0x40000000
#define SC8180X_HPD_IRQ_MASK		0x80000000

static void pmic_glink_altmode_sc8180xp_notify(struct pmic_glink_altmode *altmode,
					       const void *data, size_t len)
{
	struct pmic_glink_altmode_port *alt_port;
	struct pmic_glink_altmode_event event = {};
	const struct usbc_sc8180x_notify *msg;
	u32 notification;
	u8 orientation;
	u8 hpd_state;
	u8 hpd_irq;
	u16 svid;
	u8 port;
	u8 mode;
	u8 mux;

	if (len != sizeof(*msg)) {
		dev_warn(altmode->dev, "invalid length of USBC_NOTIFY indication: %zd\n", len);
		return;
	}

	msg = data;
	notification = le32_to_cpu(msg->notification);
	port = FIELD_GET(SC8180X_PORT_MASK, notification);
	orientation = FIELD_GET(SC8180X_ORIENTATION_MASK, notification);
	mux = FIELD_GET(SC8180X_MUX_MASK, notification);
	mode = FIELD_GET(SC8180X_MODE_MASK, notification);
	hpd_state = FIELD_GET(SC8180X_HPD_STATE_MASK, notification);
	hpd_irq = FIELD_GET(SC8180X_HPD_IRQ_MASK, notification);

	svid = mux == 2 ? USB_TYPEC_DP_SID : 0;

	if (port >= ARRAY_SIZE(altmode->ports) || !altmode->ports[port].altmode) {
		dev_dbg(altmode->dev, "notification on undefined port %d\n", port);
		return;
	}

	if (orientation > 2 || (svid == USB_TYPEC_DP_SID && mode > DP_PIN_ASSIGN_F))
		return;
	alt_port = &altmode->ports[port];
	event.orientation = pmic_glink_altmode_orientation(orientation);
	event.svid = svid;
	event.mode = mode;
	event.mux_ctrl = mux;
	event.hpd_state = hpd_state;
	event.hpd_irq = hpd_irq;
	pmic_glink_altmode_queue(alt_port, &event);
}

#define SC8280XP_DPAM_MASK	0x3f
#define SC8280XP_HPD_STATE_MASK BIT(6)
#define SC8280XP_HPD_IRQ_MASK	BIT(7)

static void pmic_glink_altmode_sc8280xp_notify(struct pmic_glink_altmode *altmode,
					       u16 svid, const void *data, size_t len)
{
	struct pmic_glink_altmode_port *alt_port;
	struct pmic_glink_altmode_event event = {};
	const struct usbc_sc8280x_tbt_data *tbt;
	const struct usbc_sc8280x_dp_data *dp;
	const struct usbc_notify *notify;
	u8 orientation;
	u8 port;

	if (len != sizeof(*notify)) {
		dev_warn(altmode->dev, "invalid length USBC_NOTIFY_IND: %zd\n",
			 len);
		return;
	}

	notify = data;
	if (altmode->uke) {
		u8 pin = notify->extended_data.dp.pin_assignment;

		if (notify->mux_ctrl == MUX_CTRL_STATE_TUNNELING ||
		    ((notify->mux_ctrl == MUX_CTRL_STATE_DP4LN ||
		      notify->mux_ctrl == MUX_CTRL_STATE_USB3_DP) &&
		     (svid != USB_TYPEC_DP_SID || pin < DPAM_HPD_C || pin > DPAM_HPD_F)))
			return;
		if ((notify->mux_ctrl == MUX_CTRL_STATE_DP4LN && pin != DPAM_HPD_C && pin != DPAM_HPD_E) ||
		    (notify->mux_ctrl == MUX_CTRL_STATE_USB3_DP && pin != DPAM_HPD_D && pin != DPAM_HPD_F))
			return;
	}

	port = notify->port_idx;
	orientation = notify->orientation;

	if (port >= ARRAY_SIZE(altmode->ports) || !altmode->ports[port].altmode) {
		dev_dbg(altmode->dev, "notification on undefined port %d\n", port);
		return;
	}

	if (orientation > 2 || notify->mux_ctrl > MUX_CTRL_STATE_TUNNELING ||
	    (orientation == 2 && notify->mux_ctrl != MUX_CTRL_STATE_NO_CONN))
		return;
	if (svid == USB_TYPEC_DP_SID && notify->mux_ctrl != MUX_CTRL_STATE_NO_CONN &&
	    (notify->extended_data.dp.pin_assignment < DPAM_HPD_A ||
	     notify->extended_data.dp.pin_assignment > DPAM_HPD_F ||
	     (notify->extended_data.dp.hpd_irq && !notify->extended_data.dp.hpd_state)))
		return;
	alt_port = &altmode->ports[port];
	event.orientation = pmic_glink_altmode_orientation(orientation);
	event.svid = svid;
	event.mux_ctrl = notify->mux_ctrl;

	if (svid == USB_TYPEC_DP_SID) {
		dp = &notify->extended_data.dp;

		event.mode = dp->pin_assignment ? dp->pin_assignment - DPAM_HPD_A : 0;
		event.hpd_state = dp->hpd_state;
		event.hpd_irq = dp->hpd_irq;
	} else if (event.mux_ctrl == MUX_CTRL_STATE_TUNNELING) {
		/* Valid for both USB4 and TBT3 */
		tbt = &notify->extended_data.tbt;

		event.tbt_data = *tbt;
	}

	pmic_glink_altmode_queue(alt_port, &event);
}

static void pmic_glink_altmode_callback(const void *data, size_t len, void *priv)
{
	struct pmic_glink_altmode *altmode = priv;
	const struct pmic_glink_hdr *hdr = data;
	u16 opcode;
	u16 svid;
	unsigned long flags;

	if (len < sizeof(*hdr) || le32_to_cpu(hdr->owner) != altmode->owner_id)
		return;
	opcode = le32_to_cpu(hdr->opcode) & 0xff;
	svid = le32_to_cpu(hdr->opcode) >> 16;

	switch (opcode) {
	case USBC_CMD_WRITE_REQ:
		if (le32_to_cpu(hdr->opcode) != USBC_CMD_WRITE_REQ ||
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP)
			return;
		spin_lock_irqsave(&altmode->event_lock, flags);
		if (altmode->pending && !altmode->stopping && !altmode->quarantined && altmode->online) {
			altmode->request_error = 0;
			altmode->pending = false;
			complete(&altmode->pan_ack);
		}
		spin_unlock_irqrestore(&altmode->event_lock, flags);
		break;
	case USBC_NOTIFY_IND:
		if (le32_to_cpu(hdr->type) != PMIC_GLINK_NOTIFY &&
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP)
			return;
		pmic_glink_altmode_sc8280xp_notify(altmode, svid, data, len);
		break;
	case USBC_SC8180X_NOTIFY_IND:
		if (le32_to_cpu(hdr->type) != PMIC_GLINK_NOTIFY &&
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP)
			return;
		pmic_glink_altmode_sc8180xp_notify(altmode, data, len);
		break;
	}
}

static void pmic_glink_altmode_put_retimer(void *data)
{
	typec_retimer_put(data);
}

static void pmic_glink_altmode_put_mux(void *data)
{
	typec_mux_put(data);
}

static void pmic_glink_altmode_put_switch(void *data)
{
	typec_switch_put(data);
}

static void pmic_glink_altmode_enable_worker(struct work_struct *work)
{
	struct pmic_glink_altmode *altmode = work_to_altmode(work);
	int ret;

	ret = pmic_glink_altmode_request(altmode, ALTMODE_PAN_EN, 0);
	if (ret)
		dev_err(altmode->dev, "failed to request altmode notifications: %d\n", ret);
}

static void pmic_glink_altmode_pdr_notify(void *priv, int state)
{
	struct pmic_glink_altmode *am = priv;
	bool online = state == SERVREG_SERVICE_STATE_UP;
	unsigned long flags;

	spin_lock_irqsave(&am->event_lock, flags);
	if (!am->stopping) {
		if (am->online != online)
			am->generation++;
		if (!online && am->online) {
			am->quarantined = true;
			am->request_error = -ECONNRESET;
			am->pending = false;
			complete_all(&am->pan_ack);
			pmic_glink_altmode_schedule_disconnect(am);
		}
		am->online = online;
		if (online && !am->quarantined)
			schedule_work(&am->enable_work);
	}
	spin_unlock_irqrestore(&am->event_lock, flags);
}

static void pmic_glink_altmode_stop(void *data)
{
	struct pmic_glink_altmode *am = data;
	unsigned long flags;
	unsigned int i;

	spin_lock_irqsave(&am->event_lock, flags);
	am->stopping = true;
	am->generation++;
	am->request_error = -ESHUTDOWN;
	am->pending = false;
	complete_all(&am->pan_ack);
	spin_unlock_irqrestore(&am->event_lock, flags);
	disable_work_sync(&am->enable_work);
	for (i = 0; i < ARRAY_SIZE(am->ports); i++) {
		struct pmic_glink_altmode_port *port = &am->ports[i];
		if (!port->altmode)
			continue;
		disable_work_sync(&port->ack_work);
		disable_delayed_work_sync(&port->work);
		drm_aux_hpd_bridge_notify(&port->bridge->dev, connector_status_disconnected);
		if (pmic_glink_altmode_safe(am, port))
			dev_warn(am->dev, "port %u cleanup indeterminate\n", i);
	}
}

static const struct of_device_id pmic_glink_altmode_of_quirks[] = {
	{ .compatible = "qcom,sc8180x-pmic-glink", .data = (void *)PMIC_GLINK_OWNER_USBC },
	{}
};

static int pmic_glink_altmode_probe(struct auxiliary_device *adev,
				    const struct auxiliary_device_id *id)
{
	struct pmic_glink_altmode_port *alt_port;
	struct pmic_glink_altmode *altmode;
	const struct of_device_id *match;
	struct fwnode_handle *fwnode;
	struct device *dev = &adev->dev;
	u32 port;
	int ret;

	altmode = devm_kzalloc_obj(dev, *altmode);
	if (!altmode)
		return -ENOMEM;

	altmode->dev = dev;
	altmode->uke = of_machine_is_compatible("xiaomi,uke");
	dev_set_drvdata(dev, altmode);

	match = of_match_device(pmic_glink_altmode_of_quirks, dev->parent);
	if (match)
		altmode->owner_id = (unsigned long)match->data;
	else
		altmode->owner_id = PMIC_GLINK_OWNER_USBC_PAN;

	INIT_WORK(&altmode->enable_work, pmic_glink_altmode_enable_worker);
	init_completion(&altmode->pan_ack);
	mutex_init(&altmode->lock);
	spin_lock_init(&altmode->event_lock);

	device_for_each_child_node(dev, fwnode) {
		ret = fwnode_property_read_u32(fwnode, "reg", &port);
		if (ret < 0) {
			dev_err(dev, "missing reg property of %pOFn\n", fwnode);
			fwnode_handle_put(fwnode);
			return ret;
		}

		if (port >= ARRAY_SIZE(altmode->ports)) {
			dev_warn(dev, "invalid connector number, ignoring\n");
			continue;
		}

		if (altmode->ports[port].altmode) {
			dev_err(dev, "multiple connector definition for port %u\n", port);
			fwnode_handle_put(fwnode);
			return -EINVAL;
		}

		alt_port = &altmode->ports[port];
		alt_port->altmode = altmode;
		alt_port->index = port;
		alt_port->hpd_status = connector_status_unknown;
		INIT_WORK(&alt_port->ack_work, pmic_glink_altmode_ack_worker);
		INIT_DELAYED_WORK(&alt_port->work, pmic_glink_altmode_worker);

		alt_port->bridge = devm_drm_dp_hpd_bridge_alloc(dev, to_of_node(fwnode));
		if (IS_ERR(alt_port->bridge)) {
			fwnode_handle_put(fwnode);
			return PTR_ERR(alt_port->bridge);
		}

		alt_port->dp_alt.svid = USB_TYPEC_DP_SID;
		alt_port->dp_alt.mode = USB_TYPEC_DP_MODE;
		alt_port->dp_alt.active = 1;

		alt_port->tbt_alt.svid = USB_TYPEC_TBT_SID;
		alt_port->tbt_alt.mode = TYPEC_TBT_MODE;
		alt_port->tbt_alt.active = 1;

		alt_port->typec_mux = fwnode_typec_mux_get(fwnode);
		if (altmode->uke && !alt_port->typec_mux) {
			fwnode_handle_put(fwnode);
			return dev_err_probe(dev, -ENODEV, "Uke requires a real mode-switch provider\n");
		}
		if (IS_ERR(alt_port->typec_mux)) {
			fwnode_handle_put(fwnode);
			return dev_err_probe(dev, PTR_ERR(alt_port->typec_mux),
					     "failed to acquire mode-switch for port: %d\n",
					     port);
		}

		ret = devm_add_action_or_reset(dev, pmic_glink_altmode_put_mux,
					       alt_port->typec_mux);
		if (ret) {
			fwnode_handle_put(fwnode);
			return ret;
		}

		alt_port->typec_retimer = fwnode_typec_retimer_get(fwnode);
		if (IS_ERR(alt_port->typec_retimer)) {
			fwnode_handle_put(fwnode);
			return dev_err_probe(dev, PTR_ERR(alt_port->typec_retimer),
					     "failed to acquire retimer-switch for port: %d\n",
					     port);
		}

		ret = devm_add_action_or_reset(dev, pmic_glink_altmode_put_retimer,
					       alt_port->typec_retimer);
		if (ret) {
			fwnode_handle_put(fwnode);
			return ret;
		}

		alt_port->typec_switch = fwnode_typec_switch_get(fwnode);
		if (altmode->uke && !alt_port->typec_switch) {
			fwnode_handle_put(fwnode);
			return dev_err_probe(dev, -ENODEV, "Uke requires a real orientation provider\n");
		}
		if (IS_ERR(alt_port->typec_switch)) {
			fwnode_handle_put(fwnode);
			return dev_err_probe(dev, PTR_ERR(alt_port->typec_switch),
					     "failed to acquire orientation-switch for port: %d\n",
					     port);
		}

		ret = devm_add_action_or_reset(dev, pmic_glink_altmode_put_switch,
					       alt_port->typec_switch);
		if (ret) {
			fwnode_handle_put(fwnode);
			return ret;
		}
	}

	for (port = 0; port < ARRAY_SIZE(altmode->ports); port++) {
		alt_port = &altmode->ports[port];
		if (!alt_port->bridge)
			continue;

		ret = devm_drm_dp_hpd_bridge_add(dev, alt_port->bridge);
		if (ret)
			return ret;
	}

	ret = devm_add_action_or_reset(dev, pmic_glink_altmode_stop, altmode);
	if (ret)
		return ret;

	altmode->client = devm_pmic_glink_client_alloc(dev,
						       altmode->owner_id,
						       pmic_glink_altmode_callback,
						       pmic_glink_altmode_pdr_notify,
						       altmode);
	if (IS_ERR(altmode->client))
		return PTR_ERR(altmode->client);

	pmic_glink_client_register(altmode->client);

	return 0;
}

static const struct auxiliary_device_id pmic_glink_altmode_id_table[] = {
	{ .name = "pmic_glink.altmode", },
	{},
};
MODULE_DEVICE_TABLE(auxiliary, pmic_glink_altmode_id_table);

static void pmic_glink_altmode_remove(struct auxiliary_device *adev)
{
	pmic_glink_altmode_stop(dev_get_drvdata(&adev->dev));
}

static struct auxiliary_driver pmic_glink_altmode_driver = {
	.name = "pmic_glink_altmode",
	.probe = pmic_glink_altmode_probe,
	.remove = pmic_glink_altmode_remove,
	.id_table = pmic_glink_altmode_id_table,
};

module_auxiliary_driver(pmic_glink_altmode_driver);

MODULE_DESCRIPTION("Qualcomm PMIC GLINK Altmode driver");
MODULE_LICENSE("GPL");
