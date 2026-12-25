// SPDX-License-Identifier: GPL-2.0-only
// Exact Uke FourSemi ABI. Never log or expose per-unit parameter contents.
#include <crypto/hash.h>
#include <linux/atomic.h>
#include <linux/capability.h>
#include <linux/cleanup.h>
#include <linux/completion.h>
#include <linux/hex.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/wait.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/power/uke-pack-voltage.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <sound/control.h>
#include <sound/soc.h>
#include <sound/uke-fs19xx-guard.h>
#include "audioreach.h"
#include "q6apm.h"
#include "uke-fs19xx-protocol.h"
#include "uke-fs19xx-runtime.h"
#include "uke-fs19xx-safety.h"
#include "uke-fs19xx-oob-backend.h"
#include "uke-fs19xx-bsg.h"

#define UKE_FS19XX_DEVICE_SCENARIO 0xffffffffU /* APM_PROP_ID_DONT_CARE */

struct q6apm_fs19xx {
	u64 attempts, prepared, failed;
	int prepare_error;
	bool vi_map_ack, tx_ack, rx_ack;
	struct mutex lock;
	struct q6apm *apm;
	struct delayed_work bsg_work;
	u64 bsg_epoch;
	uke_fs_generation model_generation;
	u32 model_match;
	uke_fs_generation probe_generation;
	u32 prepared_match;
	bool probe_armed;
	bool bsg_demand;
	int bsg_voltage_uv;
	wait_queue_head_t ready_wait;
	unsigned long ready_deadline;
	bool ready_wait_started;
	struct uke_fs19xx_state data;
	struct audioreach_graph *owner;
	struct crypto_shash *sha256;
	bool removing;
	bool admitted;
	uke_fs_generation provision_generation;
};

#include "uke-fs19xx-initial-ready.h"
/* Observe only existing, synchronous SET_CFG completions. No new DSP
 * command, payload, calibration or writable control is exposed here.
 */
static ssize_t fs19xx_dsp_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct q6apm *apm = dev_get_drvdata(dev);
	struct q6apm_fs19xx *fs = apm ? apm->fs19xx : NULL;
	bool live;

	if (!fs)
		return -ENODEV;
	guard(mutex)(&fs->lock);
	if (!fs->admitted || fs->removing)
		return -ENODEV;
	live = fs->owner && fs->data.calibrated &&
		(fs->data.status == UKE_FS_PREPARED || fs->data.status == UKE_FS_RUNNING);
	return sysfs_emit(buf,
			  "attempts=%llu prepared=%llu failed=%llu running=%u vi_map_ack=%u tx_ack=%u rx_ack=%u last_error=%d\n",
			  fs->attempts, fs->prepared, fs->failed,
			  live && fs->data.status == UKE_FS_RUNNING,
			  live && fs->vi_map_ack, live && fs->tx_ack,
			  live && fs->rx_ack, fs->prepare_error);
}
static DEVICE_ATTR_ADMIN_RO(fs19xx_dsp);
static struct attribute *fs19xx_dsp_attrs[] = { &dev_attr_fs19xx_dsp.attr, NULL };
static const struct attribute_group fs19xx_dsp_group = { .attrs = fs19xx_dsp_attrs };

/* No pointer into a removable APM device is exposed to an amplifier. */
static DEFINE_MUTEX(fs19xx_listeners_lock);
static BLOCKING_NOTIFIER_HEAD(fs19xx_listeners);
static unsigned int fs19xx_positions;
static DEFINE_SPINLOCK(fs19xx_guard_lock);
static struct uke_fs_guard fs19xx_guard;

/*
 * The fitted DSP uses a fixed RX instance across OPENs. Keep its reuse
 * blocked from publication until a matching terminal response. Neither
 * GRAPH_CLOSE nor AP endpoint removal attests that disposition. A timeout
 * leaves the module reference and latch intact for the rest of the boot.
 */
static bool fs19xx_bsg_pending;
static atomic64_t fs19xx_bsg_tokens = ATOMIC64_INIT(0);

bool q6apm_fs19xx_bsg_reusable(void)
{
	return !READ_ONCE(fs19xx_bsg_pending);
}

struct fs19xx_bsg_reply {
	struct completion terminal;
	u32 port;
	u32 token;
	u32 status;
	bool received;
};

static int fs19xx_bsg_reply(const struct gpr_resp_pkt *packet, void *data, int op)
{
	struct fs19xx_bsg_reply *reply = data;
	struct uke_rb_envelope h;

	if (op || !packet || packet->payload_size != 8 ||
	    packet->hdr.token != reply->token || reply->received)
		return 0;
	h = (struct uke_rb_envelope) {
		.version = packet->hdr.version,
		.header_words = packet->hdr.hdr_size,
		.packet_bytes = packet->hdr.pkt_size,
		.reserved = packet->hdr.reserved,
		.source_domain = packet->hdr.src_domain,
		.destination_domain = packet->hdr.dest_domain,
		.source_port = packet->hdr.src_port,
		.destination_port = packet->hdr.dest_port,
		.token = packet->hdr.token,
		.opcode = packet->hdr.opcode,
	};
	if (uke_bsg_terminal(&h, READ_ONCE(reply->port), reply->token, packet->payload, 8)) {
		reply->status = uke_rb_word((u8 *)packet->payload + 4);
		reply->received = true;
		complete(&reply->terminal);
	}
	return 0;
}

static bool fs19xx_bsg_active(struct q6apm_fs19xx *fs, u64 epoch)
{
	lockdep_assert_held(&fs->lock);
	return !fs->removing && fs->owner && fs->bsg_epoch == epoch &&
	       fs->data.status == UKE_FS_RUNNING;
}

static int fs19xx_bsg_publish(struct q6apm_fs19xx *fs, u64 epoch,
			     uke_fs_generation generation, int voltage,
			     unsigned long sampled)
{
	const size_t bytes = GPR_HDR_SIZE + UKE_BSG_REQUEST_BYTES;
	struct fs19xx_bsg_reply reply = {};
	struct gpr_pkt *packet;
	gpr_port_t *port;
	unsigned long flags;
	u64 token;
	int sent = -ESTALE;

	token = atomic64_inc_return(&fs19xx_bsg_tokens);
	if (token >= UKE_BSG_TOKEN_BASE)
		return -EOVERFLOW;
	token += UKE_BSG_TOKEN_BASE;
	reply.token = token;
	init_completion(&reply.terminal);
	packet = kzalloc(bytes, GFP_KERNEL);
	if (!packet)
		return -ENOMEM;
	port = gpr_alloc_port(fs->apm->gdev, fs->apm->dev, fs19xx_bsg_reply, &reply);
	if (IS_ERR(port)) {
		sent = PTR_ERR(port);
		goto free_packet;
	}
	WRITE_ONCE(reply.port, port->id);
	packet->hdr.version = GPR_PKT_VER;
	packet->hdr.hdr_size = GPR_PKT_HEADER_WORD_SIZE;
	packet->hdr.pkt_size = bytes;
	packet->hdr.src_domain = GPR_DOMAIN_ID_APPS;
	packet->hdr.dest_domain = GPR_DOMAIN_ID_ADSP;
	packet->hdr.src_port = port->id;
	packet->hdr.dest_port = UKE_BSG_APM_PORT;
	packet->hdr.token = token;
	packet->hdr.opcode = UKE_BSG_SET_CFG;
	uke_bsg_encode((u8 *)packet->payload, voltage);

	mutex_lock(&fs->lock);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (!fs19xx_bsg_pending && fs19xx_bsg_active(fs, epoch) &&
	    uke_fs_guard_running(&fs19xx_guard) && fs19xx_guard.generation == generation &&
	    time_before(jiffies, sampled + msecs_to_jiffies(UKE_BSG_INTERVAL_MS)) &&
	    try_module_get(THIS_MODULE)) {
		WRITE_ONCE(fs19xx_bsg_pending, true);
		sent = gpr_send_port_pkt(port, packet);
		/* A negative trysend result precedes publication on fitted GLINK. */
		if (sent < 0) {
			WRITE_ONCE(fs19xx_bsg_pending, false);
			module_put(THIS_MODULE);
		}
	}
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	mutex_unlock(&fs->lock);

	if (sent >= 0)
		wait_for_completion_timeout(&reply.terminal, msecs_to_jiffies(250));
	/* The router drains callbacks under its dispatch mutex before returning. */
	gpr_free_port(port);
	if (sent >= 0 && reply.received) {
		spin_lock_irqsave(&fs19xx_guard_lock, flags);
		WRITE_ONCE(fs19xx_bsg_pending, false);
		spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
		module_put(THIS_MODULE);
		sent = reply.status ? -EREMOTEIO : 0;
	} else if (sent >= 0) {
		dev_err(fs->apm->dev, "FourSemi battery update disposition unknown; speaker graph quarantined\n");
		q6apm_fs19xx_fault();
		sent = -ETIMEDOUT;
	}
free_packet:
	kfree(packet);
	return sent;
}

static void fs19xx_bsg_schedule(struct q6apm_fs19xx *fs, unsigned long delay)
{
	lockdep_assert_held(&fs->lock);
	mod_delayed_work(system_freezable_wq, &fs->bsg_work, delay);
}

static void fs19xx_bsg_disarm(struct q6apm_fs19xx *fs)
{
	lockdep_assert_held(&fs->lock);
	fs->bsg_epoch++;
	fs->model_match = 0;
	fs->prepared_match = 0;
	fs->probe_armed = false;
	fs->bsg_demand = false;
	fs->bsg_voltage_uv = 0;
	cancel_delayed_work(&fs->bsg_work);
}

static void fs19xx_bsg_work(struct work_struct *work)
{
	struct q6apm_fs19xx *fs = container_of(to_delayed_work(work),
					      struct q6apm_fs19xx, bsg_work);
	typeof(qcom_battmgr_uke_read_pack_voltage_uv) *read_voltage;
	struct uke_rb_bsg_info info;
	uke_fs_generation generation;
	unsigned long flags, sampled;
	bool active, demand;
	int voltage, previous, ret;
	u64 epoch;

	mutex_lock(&fs->lock);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	epoch = fs->bsg_epoch;
	active = fs19xx_bsg_active(fs, epoch) && uke_fs_guard_running(&fs19xx_guard);
	generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	demand = fs->bsg_demand;
	previous = fs->bsg_voltage_uv;
	mutex_unlock(&fs->lock);
	if (!active)
		return;
	if (!demand &&
	    (q6apm_fs19xx_read_bsg_info(fs->apm, &info) || !uke_bsg_wants_voltage(&info)))
		return;

	read_voltage = symbol_get(qcom_battmgr_uke_read_pack_voltage_uv);
	if (!read_voltage)
		return;
	sampled = jiffies;
	ret = read_voltage(&voltage);
	symbol_put(qcom_battmgr_uke_read_pack_voltage_uv);
	if (!ret && uke_bsg_voltage_changed(previous, voltage)) {
		ret = fs19xx_bsg_publish(fs, epoch, generation, voltage, sampled);
		if (!ret)
			previous = voltage;
		if (ret == -ETIMEDOUT || ret == -EREMOTEIO)
			return;
	}
	guard(mutex)(&fs->lock);
	if (!fs19xx_bsg_active(fs, epoch) || !q6apm_fs19xx_running())
		return;
	fs->bsg_voltage_uv = previous;
	fs->bsg_demand = true;
	fs19xx_bsg_schedule(fs, msecs_to_jiffies(UKE_BSG_INTERVAL_MS));
}

bool q6apm_fs19xx_configured(void)
{
	unsigned long flags;
	bool configured;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	configured = uke_fs_guard_configured(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return configured;
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_configured);
bool q6apm_fs19xx_running(void)
{
	unsigned long flags;
	bool running;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return running;
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_running);

static int fs19xx_gate(unsigned int mode)
{
	unsigned long flags;
	bool publish_after_mute;
	int ret = 0;

	guard(mutex)(&fs19xx_listeners_lock);
	if (mode && fs19xx_positions != 15)
		return -ENODEV;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	/* During STOP, an unnotified amplifier still has a live DSP graph.
	 * Publish mode1 only after every DAC mute has been read back, so a
	 * pending health worker cannot mistake sequential mute for a fault.
	 */
	publish_after_mute = mode == 1 && uke_fs_guard_running(&fs19xx_guard);
	if (!publish_after_mute)
		ret = uke_fs_guard_mode(&fs19xx_guard, mode);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (ret)
		return ret;
	ret = notifier_to_errno(blocking_notifier_call_chain(&fs19xx_listeners, mode, NULL));
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (publish_after_mute && !ret)
		ret = uke_fs_guard_mode(&fs19xx_guard, mode);
	if (mode && (!uke_fs_guard_configured(&fs19xx_guard) || fs19xx_guard.mode != mode))
		ret = -EIO;
	if (ret) {
		uke_fs_guard_trip(&fs19xx_guard);
	}
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (ret)
		blocking_notifier_call_chain(&fs19xx_listeners, 0, NULL);
	return ret;
}

static void fs19xx_fault_work_fn(struct work_struct *work)
{
	fs19xx_gate(0);
}
static DECLARE_WORK(fs19xx_fault_work, fs19xx_fault_work_fn);

/* Callable under a codec mutex: physical mute runs outside that mutex. */
void q6apm_fs19xx_fault(void)
{
	unsigned long flags;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	uke_fs_guard_trip(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	queue_work(system_highpri_wq, &fs19xx_fault_work);
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_fault);

/* Codec mutex held: decide under the same lock that publishes gate zero. */
bool q6apm_fs19xx_output_fault(void)
{
	unsigned long flags;

	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (!fs19xx_guard.faulted && fs19xx_guard.mode == 0) {
		spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
		return false;
	}
	uke_fs_guard_trip(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	queue_work(system_highpri_wq, &fs19xx_fault_work);
	return true;
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_output_fault);

int q6apm_fs19xx_register(struct notifier_block *listener, unsigned int position)
{
	int ret;

	if (!position || position > 8 || !is_power_of_2(position))
		return -EINVAL;
	guard(mutex)(&fs19xx_listeners_lock);
	if (q6apm_fs19xx_configured() || (fs19xx_positions & position))
		return -EBUSY;
	ret = blocking_notifier_chain_register(&fs19xx_listeners, listener);
	if (!ret)
		fs19xx_positions |= position;
	return ret;
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_register);

void q6apm_fs19xx_unregister(struct notifier_block *listener, unsigned int position)
{
	unsigned long flags;
	mutex_lock(&fs19xx_listeners_lock);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	uke_fs_guard_trip(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	blocking_notifier_call_chain(&fs19xx_listeners, 0, NULL);
	blocking_notifier_chain_unregister(&fs19xx_listeners, listener);
	fs19xx_positions &= ~position;
	mutex_unlock(&fs19xx_listeners_lock);
	/* All codec workers are drained before their final unregister action. */
	flush_work(&fs19xx_fault_work);
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_unregister);

static void fs19xx_free_hash(void *context)
{
	crypto_free_shash(context);
}

int q6apm_fs19xx_init(struct q6apm *apm)
{
	struct q6apm_fs19xx *fs;
	bool admitted = false;
	int ret;

	/* Controls may cache calibration on Uke while its legacy graph stays intact.
	 * Hardware/graph admission remains a separate, immutable DT decision.
	 */
	if (!of_machine_is_compatible("xiaomi,uke"))
		return 0;
#ifndef UKE_FS19XX_CONTROLS_ONLY
	admitted = of_property_read_bool(apm->dev->of_node, "xiaomi,fs19xx-protected");
#endif
	if (admitted) {
		ret = q6apm_fs19xx_oob_ready();
		if (ret)
			return ret;
	}
	fs = devm_kzalloc(apm->dev, sizeof(*fs), GFP_KERNEL);
	if (!fs)
		return admitted ? -ENOMEM : 0;
	mutex_init(&fs->lock);
	fs->apm = apm;
	INIT_DELAYED_WORK(&fs->bsg_work, fs19xx_bsg_work);
	init_waitqueue_head(&fs->ready_wait);
	fs->admitted = admitted;
	fs->sha256 = crypto_alloc_shash("sha256", 0, 0);
	if (IS_ERR(fs->sha256))
		return admitted ? PTR_ERR(fs->sha256) : 0;
	ret = devm_add_action_or_reset(apm->dev, fs19xx_free_hash, fs->sha256);
	if (ret)
		return admitted ? ret : 0;
	apm->fs19xx = fs;
	if (admitted && devm_device_add_group(apm->dev, &fs19xx_dsp_group))
		dev_warn(apm->dev, "DSP status unavailable\n");
	return 0;
}

static bool fs19xx_verify(void *context, unsigned int slot, const u8 *data, size_t bytes)
{
	struct q6apm_fs19xx *fs = context;
	SHASH_DESC_ON_STACK(desc, fs->sha256);
	u8 digest[32], expected[32];
	bool valid;

	desc->tfm = fs->sha256;
	if (hex2bin(expected, uke_fs19xx_parameters[slot].sha256, sizeof(expected)))
		return false;
	valid = !crypto_shash_digest(desc, data, bytes, digest) &&
		!memcmp(digest, expected, sizeof(digest));
	shash_desc_zero(desc);
	return valid;
}

static int fs19xx_control_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	info->type = SNDRV_CTL_ELEM_TYPE_BYTES;
	info->count = UKE_FS19XX_FRAME_BYTES;
	return 0;
}
static int fs19xx_control_put(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	unsigned long flags;
	int ret;

	if (!capable(CAP_SYS_RAWIO))
		return -EPERM;
	guard(mutex)(&fs->lock);
	if (fs->removing)
		return -ENODEV;
	ret = uke_fs19xx_provision(&fs->data, value->value.bytes.data,
		UKE_FS19XX_FRAME_BYTES, fs->owner != NULL, fs19xx_verify, fs);
	if (!ret && fs->data.status == UKE_FS_STAGING &&
	    uke_fs19xx_word(value->value.bytes.data + 4) == UKE_FS_BEGIN) {
		spin_lock_irqsave(&fs19xx_guard_lock, flags);
		fs->probe_armed = false;
		fs->provision_generation = fs19xx_guard.generation;
		spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	}
	if (!ret && fs->data.status == UKE_FS_READY) {
		/* An older mute job must complete before a new transaction can arm. */
		flush_work(&fs19xx_fault_work);
		spin_lock_irqsave(&fs19xx_guard_lock, flags);
		ret = uke_fs_guard_reprovision(&fs19xx_guard, fs->provision_generation);
		spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
		if (ret) {
			uke_fs19xx_erase(&fs->data);
			fs->data.status = UKE_FS_FAULT;
		}
	}
	/* The control core does not retain this write value; erase its copy too. */
	memzero_explicit(value->value.bytes.data, UKE_FS19XX_FRAME_BYTES);
	wake_up_all(&fs->ready_wait);
	return ret ? ret : 1;
}
static const char * const fs19xx_state_names[] = {
	"Empty", "Staging", "Ready", "Prepared", "Running", "Fault",
};
static int fs19xx_state_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	return snd_ctl_enum_info(info, 1, ARRAY_SIZE(fs19xx_state_names), fs19xx_state_names);
}
static int fs19xx_state_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	unsigned long flags;
	unsigned int state;
	bool faulted, running;
	guard(mutex)(&fs->lock);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	faulted = fs19xx_guard.faulted;
	running = uke_fs_guard_running(&fs19xx_guard);
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	state = fs->data.status;
	if (faulted)
		state = UKE_FS_FAULT;
	else if (state == UKE_FS_RUNNING &&
		 (!running || !fs->admitted || fs->removing || !fs->owner))
		/*
		 * Quiesce revokes the gate before the graph-close command completes.
		 * Only cached provisioning is known while that teardown is in flight.
		 */
		state = UKE_FS_READY;
	value->value.enumerated.item[0] = state;
	return 0;
}
#include "uke-fs19xx-enable-control.h"
/* Read-only host format check. This does not establish DSP application. */
extern bool uke_fs19xx_pal_input(const u32 *positions, const u8 *records);

static const char * const fs19xx_pal_names[] = {
	"Unavailable", "Incompatible", "Compatible",
};

static int fs19xx_pal_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	return snd_ctl_enum_info(info, 1, ARRAY_SIZE(fs19xx_pal_names), fs19xx_pal_names);
}

static int fs19xx_pal_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	struct uke_fs19xx_state *data;
	unsigned long flags;
	bool faulted;

	static_assert(sizeof(data->re25) == 96);
	static_assert(sizeof(data->positions) == 4 * sizeof(u32));

	value->value.enumerated.item[0] = 0;
	/* Optional mixer readback: report unavailable on ordinary enumeration. */
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;

	guard(mutex)(&fs->lock);
	data = &fs->data;
	if (fs->removing || !fs->admitted || !data->calibrated ||
	    (data->status != UKE_FS_READY && data->status != UKE_FS_PREPARED &&
	     data->status != UKE_FS_RUNNING))
		return 0;

	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	faulted = fs19xx_guard.faulted;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!faulted)
		value->value.enumerated.item[0] =
			uke_fs19xx_pal_input(data->positions, data->re25) ? 2 : 1;
	return 0;
}

static const struct snd_kcontrol_new fs19xx_pal_control = {
	.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
	.name = "FS19xx PAL Input Format",
	.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	.info = fs19xx_pal_info,
	.get = fs19xx_pal_get,
};

/* Result of the last successful coil query in this active playback epoch. */
static const char * const fs19xx_model_names[] = {
	"Unavailable", "Neither", "Staged only", "Preset only", "Both",
};

static int fs19xx_model_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	return snd_ctl_enum_info(info, 2, ARRAY_SIZE(fs19xx_model_names), fs19xx_model_names);
}

static int fs19xx_model_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	unsigned long flags;

	value->value.enumerated.item[0] = 0;
	value->value.enumerated.item[1] = 0;
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (fs->removing || !fs->owner || !fs->admitted || !fs->data.calibrated ||
	    fs->data.status != UKE_FS_RUNNING ||
	    (fs->model_match & 0xff) >= ARRAY_SIZE(fs19xx_model_names) ||
	    (fs->model_match >> 8) >= ARRAY_SIZE(fs19xx_model_names))
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (uke_fs_guard_running(&fs19xx_guard) &&
	    fs->model_generation == fs19xx_guard.generation) {
		value->value.enumerated.item[0] = fs->model_match & 0xff;
		value->value.enumerated.item[1] = fs->model_match >> 8;
	}
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return 0;
}

static const struct snd_kcontrol_new fs19xx_model_control = {
	.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
	.name = "FS19xx Last Coil Match",
	.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	.info = fs19xx_model_info,
	.get = fs19xx_model_get,
};

/* Query the fixed class 7 reference field only on an explicitly requested
 * privileged read. No cached value survives an error, stop or graph change.
 */
static int fs19xx_r25_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	return snd_ctl_enum_info(info, 1, ARRAY_SIZE(fs19xx_model_names), fs19xx_model_names);
}

static int fs19xx_r25_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	uke_fs_generation generation;
	unsigned long flags;
	unsigned int match = 0;
	bool running;

	value->value.enumerated.item[0] = 0;
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!fs->admitted || fs->removing || !fs->owner ||
	    fs->data.status != UKE_FS_RUNNING || !fs->data.calibrated)
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard);
	generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!running || q6apm_fs19xx_read_r25(apm, &match, &fs->data) ||
	    match >= ARRAY_SIZE(fs19xx_model_names))
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (uke_fs_guard_running(&fs19xx_guard) && fs19xx_guard.generation == generation)
		value->value.enumerated.item[0] = match;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return 0;
}

static const struct snd_kcontrol_new fs19xx_r25_control = {
	.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
	.name = "FS19xx DSP R25 Match",
	.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	.info = fs19xx_r25_info,
	.get = fs19xx_r25_get,
};

extern u32 uke_fs19xx_pal_separation(const u32 *, const u8 *, const u8 *);

static int fs19xx_separation_get(struct snd_kcontrol *ctl, struct snd_ctl_elem_value *v)
{
	struct snd_soc_component *component = snd_kcontrol_chip(ctl);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	unsigned long flags;
	u32 result;

	v->value.enumerated.item[0] = 0;
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (fs->removing || !fs->admitted || !fs->data.calibrated ||
	    (fs->data.status != UKE_FS_READY && fs->data.status != UKE_FS_RUNNING &&
	     fs->data.status != UKE_FS_PREPARED))
		return 0;
	result = uke_fs19xx_pal_separation(fs->data.positions, fs->data.re25, fs->data.tuning);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (!fs19xx_guard.faulted && result <= 3)
		v->value.enumerated.item[0] = result;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return 0;
}

static int fs19xx_probe_get(struct snd_kcontrol *ctl, struct snd_ctl_elem_value *v)
{
	struct snd_soc_component *component = snd_kcontrol_chip(ctl);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;

	v->value.integer.value[0] = 0;
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!fs->removing && fs->admitted)
		v->value.integer.value[0] = fs->probe_armed;
	return 0;
}

/* Only request a fixed GET on the next preparation. No parameters,
 * calibration data or hardware settings are accepted through this ABI.
 */
static int fs19xx_probe_put(struct snd_kcontrol *ctl, struct snd_ctl_elem_value *v)
{
	struct snd_soc_component *component = snd_kcontrol_chip(ctl);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	long arm = v->value.integer.value[0];
	unsigned long flags;
	bool changed;

	if (!capable_noaudit(CAP_SYS_RAWIO))
		return -EPERM;
	if (arm != 0 && arm != 1)
		return -EINVAL;
	if (!fs)
		return -ENODEV;
	guard(mutex)(&fs->lock);
	if (!fs->admitted || fs->removing)
		return -ENODEV;
	if (arm && (fs->owner || fs->data.status != UKE_FS_READY || !fs->data.calibrated))
		return -EBUSY;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (arm && (fs19xx_guard.faulted || fs19xx_guard.mode)) {
		spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
		return -EIO;
	}
	changed = fs->probe_armed != arm;
	fs->probe_armed = arm;
	if (arm)
		fs->probe_generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return changed;
}

static void fs19xx_probe_prepared(struct q6apm_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	unsigned long flags;
	unsigned int match = 0;
	bool valid;

	lockdep_assert_held(&fs->lock);
	fs->prepared_match = 0;
	if (!fs->probe_armed)
		return;
	fs->probe_armed = false;
	if (fs->owner != graph->ar_graph || !fs->owner || fs->removing ||
	    !fs->admitted || !fs->data.calibrated || fs->data.status != UKE_FS_PREPARED)
		return;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	valid = !fs19xx_guard.faulted && fs19xx_guard.mode == 1 &&
		fs19xx_guard.generation == fs->probe_generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!valid || q6apm_fs19xx_prepared_r25(graph->apm, &match, &fs->data) ||
	    match >= ARRAY_SIZE(fs19xx_model_names))
		return;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (!fs19xx_guard.faulted && fs19xx_guard.mode == 1 &&
	    fs19xx_guard.generation == fs->probe_generation)
		fs->prepared_match = match;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
}

static int fs19xx_prepared_match_get(struct snd_kcontrol *ctl, struct snd_ctl_elem_value *v)
{
	struct snd_soc_component *component = snd_kcontrol_chip(ctl);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	unsigned long flags;

	v->value.enumerated.item[0] = 0;
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!fs->owner || fs->removing || !fs->admitted || !fs->data.calibrated ||
	    fs->data.status != UKE_FS_RUNNING)
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	if (uke_fs_guard_running(&fs19xx_guard) &&
	    fs19xx_guard.generation == fs->probe_generation)
		v->value.enumerated.item[0] = fs->prepared_match;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	return 0;
}

static int fs19xx_separation_info(struct snd_kcontrol *ctl, struct snd_ctl_elem_info *info)
{
	static const char * const names[] = {"Unavailable", "Preset overlap",
					     "Repeated target", "Distinct targets"};

	return snd_ctl_enum_info(info, 1, ARRAY_SIZE(names), names);
}

static const struct snd_kcontrol_new fs19xx_probe_controls[] = {
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "FS19xx Factory R25 Separation",
		.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
		.info = fs19xx_separation_info,
		.get = fs19xx_separation_get,
	}, {
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "FS19xx Probe Next Prepare",
		.access = SNDRV_CTL_ELEM_ACCESS_READWRITE | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
		.info = snd_ctl_boolean_mono_info,
		.get = fs19xx_probe_get,
		.put = fs19xx_probe_put,
	}, {
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "FS19xx Prepared R25 Match",
		.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
		.info = fs19xx_r25_info,
		.get = fs19xx_prepared_match_get,
	},
};

static const struct snd_kcontrol_new fs19xx_controls[] = {
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = UKE_FS19XX_CONTROL,
	  /* alsactl must not serialize a zero readback and replay it over READY. */
	  .access = SNDRV_CTL_ELEM_ACCESS_WRITE | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	  .info = fs19xx_control_info, .put = fs19xx_control_put },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = UKE_FS19XX_STATUS,
	  .access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	  .info = fs19xx_state_info, .get = fs19xx_state_get },
	UKE_FS19XX_ENABLE_CONTROL,
	UKE_FS19XX_PREDICTION_CONTROL,
	UKE_FS19XX_COIL_CONTROL,
};
int q6apm_fs19xx_controls(struct snd_soc_component *component)
{
	struct q6apm *apm = dev_get_drvdata(component->dev);
	int ret;
	if (!apm->fs19xx)
		return 0;
	ret = snd_soc_add_component_controls(component, fs19xx_controls, ARRAY_SIZE(fs19xx_controls));
	/* Preserve the card probe outcome if the additional diagnostic is unavailable. */
	if (!ret && apm->fs19xx->admitted)
		snd_soc_add_component_controls(component, &fs19xx_bsg_control, 1);
	if (!ret && apm->fs19xx->admitted)
		snd_soc_add_component_controls(component, &fs19xx_pal_control, 1);
	if (!ret && apm->fs19xx->admitted)
		snd_soc_add_component_controls(component, &fs19xx_model_control, 1);
	if (!ret && apm->fs19xx->admitted)
		snd_soc_add_component_controls(component, &fs19xx_r25_control, 1);
	if (!ret && apm->fs19xx->admitted)
		snd_soc_add_component_controls(component, fs19xx_probe_controls,
					       ARRAY_SIZE(fs19xx_probe_controls));
	/* Optional diagnostics cannot take down the existing unprotected sound card. */
	return apm->fs19xx->admitted ? ret : 0;
}

bool q6apm_fs19xx_graph(struct q6apm_graph *graph)
{
	return graph->apm->fs19xx && graph->apm->fs19xx->admitted && graph->id == 40;
}
EXPORT_SYMBOL_GPL(q6apm_fs19xx_graph);

#define UKE_FS19XX_SIMPLE_SPLITTER 0x07001011
#define UKE_FS19XX_VI_SPLITTER_BIT 32U
#define UKE_FS19XX_VI_READER_BIT 64U

static bool fs19xx_vi_link(const struct audioreach_module *module, unsigned int index,
			  u32 output, u32 destination)
{
	return module->src_mod_op_port_id[index] == output &&
	       module->dst_mod_inst_id[index] == destination &&
	       module->dst_mod_ip_port_id[index] == 2;
}

static int fs19xx_vi_capture_group(const struct audioreach_sub_graph *sg)
{
	switch (sg->sub_graph_id) {
	case UKE_FS19XX_PLAYBACK_SG_ID:
		return 1;
	case UKE_FS19XX_FEEDBACK_SG_ID:
		return 2;
	case UKE_FS19XX_CAPTURE_SG_ID:
		return 4;
	default:
		return 0;
	}
}

int q6apm_fs19xx_claim(struct audioreach_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	struct audioreach_sub_graph *sg;
	struct audioreach_container *container;
	struct audioreach_module *module;
	unsigned int found = 0, groups = 0;
	bool capture;
	int ret;

	if (!fs || !fs->admitted || graph->id != 40)
		return 0;
	ret = fs19xx_wait_initial_ready(fs);
	if (ret)
		return ret;
	guard(mutex)(&fs->lock);
	if (fs->removing || fs->owner || fs->data.status != UKE_FS_READY)
		return -ENODATA;
	if (!q6apm_fs19xx_bsg_reusable())
		return -EBUSY;
	capture = IS_ENABLED(CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC) &&
		  graph->info->num_sub_graphs == 3;
	list_for_each_entry(sg, &graph->info->sg_list, node) {
		unsigned int group = 0;

		if (capture) {
			group = fs19xx_vi_capture_group(sg);
			if (!group || (groups & group) || sg->num_containers != 1 ||
			    sg->perf_mode != 2)
				return -EINVAL;
			groups |= group;
		}
		list_for_each_entry(container, &sg->container_list, node) {
			if (container->capability_id != 0x0b001001 || container->proc_domain != 2 ||
			    container->graph_pos != 4)
				return -EINVAL;
			if (capture) {
				u32 instance = sg->sub_graph_id + 0x1000;
				u32 stack = group == 2 ? 16384 : 8192;
				u32 modules = group == 4 ? 1 : 3;

				if (container->container_id != instance ||
				    container->stack_size != stack ||
				    container->num_modules != modules)
					return -EINVAL;
			}
			list_for_each_entry(module, &container->modules_list, node) {
				unsigned int bit, instance, destination, direction, subgraph;
				u32 inputs = 1, outputs = 1, links;
				switch (module->module_id) {
				case UKE_FS19XX_RX_MODULE:
					if (module->instance_id != UKE_FS19XX_RX_IID ||
					    module->ctrl_link.first_instance != UKE_FS19XX_RX_IID ||
					    module->ctrl_link.second_instance != UKE_FS19XX_TX_IID ||
					    module->ctrl_link.first_port != 0x80000000 ||
					    module->ctrl_link.second_port != 0x80000000 ||
					    module->ctrl_link.intent != 0x08001231 ||
					    module->ctrl_link.heap != 1)
						return -EINVAL;
					bit = 1; break;
				case UKE_FS19XX_TX_MODULE:
					if (module->instance_id != UKE_FS19XX_TX_IID) return -EINVAL;
					bit = 2; break;
				case MODULE_ID_TDM_SINK: bit = 4; goto tdm;
				case MODULE_ID_TDM_SOURCE: bit = 8;
				tdm:
					if (module->hw_interface_type != 3 || module->hw_interface_idx ||
					    module->slot_mask != 15 || module->nslots_per_frame != 4 ||
					    module->slot_width != 32 || module->sync_src != 1 ||
					    module->data_format != 1 || module->ctrl_data_out_enable != 1 ||
					    module->sync_mode || module->ctrl_invert_sync_pulse ||
					    module->ctrl_sync_data_delay != 1 ||
					    module->active_lane_mask != (bit == 4 ? 2 : 1)) return -EINVAL;
					break;
				case MODULE_ID_MFC: bit = 16; break;
				case UKE_FS19XX_SIMPLE_SPLITTER:
					if (!capture)
						return -EINVAL;
					bit = UKE_FS19XX_VI_SPLITTER_BIT;
					break;
				case MODULE_ID_RD_SHARED_MEM_EP:
					if (!capture)
						return -EINVAL;
					bit = UKE_FS19XX_VI_READER_BIT;
					break;
				default: return -EINVAL;
				}
				switch (bit) {
				case 1: instance = 0x4040; destination = 0x4433; break;
				case 2: instance = 0x49fd; destination = 0; break;
				case 4:
					instance = 0x4433;
					destination = 0;
					outputs = 0;
					break;
				case 8:
					instance = 0x4960;
					destination = capture ? UKE_FS19XX_SPLITTER_IID : 0x49fd;
					inputs = 0;
					break;
				case UKE_FS19XX_VI_SPLITTER_BIT:
					instance = UKE_FS19XX_SPLITTER_IID;
					destination = 0x49fd;
					outputs = 2;
					break;
				case UKE_FS19XX_VI_READER_BIT:
					instance = UKE_FS19XX_CAPTURE_IID;
					destination = 0;
					outputs = 0;
					break;
				default: instance = 0x442e; destination = 0x4040; break;
				}
				direction = (bit == 1 || bit == 4 || bit == 16) ?
					    APM_SUB_GRAPH_DIRECTION_RX : APM_SUB_GRAPH_DIRECTION_TX;
				subgraph = direction == APM_SUB_GRAPH_DIRECTION_TX ?
					   UKE_FS19XX_FEEDBACK_SG_ID : UKE_FS19XX_PLAYBACK_SG_ID;
				if (bit == UKE_FS19XX_VI_READER_BIT)
					subgraph = UKE_FS19XX_CAPTURE_SG_ID;
				links = bit == UKE_FS19XX_VI_SPLITTER_BIT ? 2 : !!destination;
				if (module->instance_id != instance || module->src_mod_inst_id != instance ||
				    module->max_ip_port != inputs || module->max_op_port != outputs ||
				    module->num_connections != links ||
				    sg->direction != direction || sg->sub_graph_id != subgraph ||
				    sg->scenario_id != UKE_FS19XX_DEVICE_SCENARIO ||
				    (bit != 1 && module->ctrl_link.first_instance))
					return -EINVAL;
				if (destination && !fs19xx_vi_link(module, 0, 1, destination))
					return -EINVAL;
				if (bit == UKE_FS19XX_VI_SPLITTER_BIT &&
				    !fs19xx_vi_link(module, 1, 3, UKE_FS19XX_CAPTURE_IID))
					return -EINVAL;
				if (found & bit) return -EINVAL;
				found |= bit;
			}
		}
	}
	if (found != (capture ? 127 : 31) || (capture && groups != 7))
		return -EINVAL;
	ret = fs19xx_gate(0);
	if (!ret) {
		fs->owner = graph;
		graph->uke_vi_capture = capture;
	}
	return ret;
}

static int fs19xx_send(void *context, u32 instance, u32 parameter, const u8 *data, size_t bytes)
{
	struct q6apm_graph *graph = context;
	struct apm_module_param_data *header;
	struct gpr_pkt *pkt;
	int ret;

	if (!bytes || bytes > 5360)
		return -EINVAL;
	if (bytes == 5360)
		return q6apm_fs19xx_oob_send(graph->apm, instance, parameter, data, bytes);
	pkt = audioreach_alloc_apm_cmd_pkt(ALIGN(sizeof(*header) + bytes, 8), APM_CMD_SET_CFG, 0);
	if (IS_ERR(pkt))
		return PTR_ERR(pkt);
	header = (void *)pkt + GPR_HDR_SIZE + APM_CMD_HDR_SIZE;
	header->module_instance_id = instance;
	header->param_id = parameter;
	header->param_size = bytes;
	header->error_code = 0;
	memcpy(header + 1, data, bytes);
	ret = q6apm_send_cmd_sync(graph->apm, pkt, 0);
	if (!ret && bytes == 4) {
		struct q6apm_fs19xx *fs = graph->apm->fs19xx;

		lockdep_assert_held(&fs->lock);
		if (instance == UKE_FS19XX_TX_IID && parameter == 0x11111601)
			fs->tx_ack = data[0] == 1;
		if (instance == UKE_FS19XX_RX_IID && parameter == 0x11111611)
			fs->rx_ack = data[0] == 1;
	}
	memzero_explicit(header + 1, bytes);
	kfree(pkt);
	return ret;
}

int q6apm_fs19xx_prepare(struct q6apm_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	/* Stock VI endpoint channel types 48..51, four 32-bit channels. */
	static const u8 vi_map[10] = {4, 0, 48, 0, 49, 0, 50, 0, 51, 0};
	int ret;
	if (!q6apm_fs19xx_graph(graph)) return 0;
	guard(mutex)(&fs->lock);
	if (fs->removing || fs->owner != graph->ar_graph) return -ENODEV;
	if (!q6apm_fs19xx_bsg_reusable())
		return -EBUSY;
	fs19xx_gate(0);
	fs->attempts++;
	fs->tx_ack = fs->rx_ack = false;
	ret = fs19xx_send(graph, 0x4960, 0x0800108a, vi_map, sizeof(vi_map));
	fs->vi_map_ack = !ret;
	if (fs->data.status == UKE_FS_PREPARED)
		fs->data.status = UKE_FS_READY;
	if (!ret) ret = uke_fs19xx_prepare(&fs->data, fs19xx_send, graph);
	fs->prepare_error = ret;
	if (!ret)
		fs->prepared++;
	if (ret) {
		fs->failed++;
		uke_fs19xx_erase(&fs->data);
		fs->data.status = UKE_FS_FAULT;
	}
	return ret;
}

int q6apm_fs19xx_prepared(struct q6apm_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	int ret;

	if (!q6apm_fs19xx_graph(graph)) return 0;
	guard(mutex)(&fs->lock);
	if (fs->data.status != UKE_FS_PREPARED) return -ENODATA;
	ret = fs19xx_gate(1);
	if (!ret)
		fs19xx_probe_prepared(graph);
	return ret;
}
int q6apm_fs19xx_started(struct q6apm_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	int ret;
	if (!q6apm_fs19xx_graph(graph)) return 0;
	guard(mutex)(&fs->lock);
	if (fs->removing || fs->data.status != UKE_FS_PREPARED) return -ENODATA;
	if (!q6apm_fs19xx_bsg_reusable())
		return -EBUSY;
	ret = fs19xx_gate(2);
	if (!ret) {
		u32 prepared = fs->prepared_match;

		fs->data.status = UKE_FS_RUNNING;
		fs19xx_bsg_disarm(fs);
		fs->prepared_match = prepared;
		fs19xx_bsg_schedule(fs, 0);
	}
	return ret;
}
int q6apm_fs19xx_stopping(struct q6apm_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	int ret;

	if (!q6apm_fs19xx_graph(graph)) return 0;
	guard(mutex)(&fs->lock);
	if (fs->removing || fs->owner != graph->ar_graph ||
	    (fs->data.status != UKE_FS_RUNNING && fs->data.status != UKE_FS_PREPARED))
		return -ENODATA;
	fs19xx_bsg_disarm(fs);
	/* Read-back DAC mute on every amplifier; retain VI until DSP STOP replies. */
	ret = fs19xx_gate(1);
	if (ret) {
		/* Also cover admission refusals before the notifier chain ran. */
		fs19xx_gate(0);
		uke_fs19xx_erase(&fs->data);
		fs->data.status = UKE_FS_FAULT;
	}
	return ret;
}

void q6apm_fs19xx_stopped(struct q6apm_graph *graph, bool failed)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	if (!q6apm_fs19xx_graph(graph)) return;
	guard(mutex)(&fs->lock);
	fs19xx_bsg_disarm(fs);
	fs19xx_gate(0);
	if (failed) {
		uke_fs19xx_erase(&fs->data);
		fs->data.status = UKE_FS_FAULT;
	} else if (fs->data.status == UKE_FS_RUNNING) {
		fs->data.status = UKE_FS_PREPARED;
	}
}
void q6apm_fs19xx_quiesce(struct audioreach_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	if (!fs || !fs->admitted || graph->id != 40) return;
	guard(mutex)(&fs->lock);
	fs19xx_bsg_disarm(fs);
	fs19xx_gate(0);
}
void q6apm_fs19xx_release(struct audioreach_graph *graph)
{
	struct q6apm_fs19xx *fs = graph->apm->fs19xx;
	if (!fs || !fs->admitted || graph->id != 40) return;
	guard(mutex)(&fs->lock);
	fs19xx_bsg_disarm(fs);
	fs19xx_gate(0);
	if (fs->owner == graph) fs->owner = NULL;
	if (graph->state < 0) {
		uke_fs19xx_erase(&fs->data);
		fs->data.status = UKE_FS_FAULT;
	} else if (!fs->removing && (fs->data.status == UKE_FS_PREPARED || fs->data.status == UKE_FS_RUNNING))
		fs->data.status = UKE_FS_READY;
}
void q6apm_fs19xx_shutdown(struct q6apm *apm)
{
	struct q6apm_fs19xx *fs = apm->fs19xx;
	if (!fs) return;
	mutex_lock(&fs->lock);
	fs->removing = true;
	wake_up_all(&fs->ready_wait);
	fs19xx_gate(0);
	uke_fs19xx_erase(&fs->data);
	mutex_unlock(&fs->lock);
	cancel_delayed_work_sync(&fs->bsg_work);
}
