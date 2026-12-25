// SPDX-License-Identifier: GPL-2.0-only
/* Uke ADSP sleep monitor. Wire layout from Xiaomi e6b285da adsp_sleepmon.c.
 * DSPPM summary only. No panic, restart, logging or power control messages.
 */
#include <linux/completion.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/rpmsg.h>
#include <linux/spinlock.h>
#include <linux/unaligned.h>

#define UKE_SLEEP_VERSION	2
#define UKE_SLEEP_HELLO		1
#define UKE_SLEEP_DSPPM		2
#define UKE_SLEEP_CLIENTS	16

/* ARM64 OEM alignment is part of the protocol. Do not export client strings. */
struct uke_sleep_client {
	u8 client[24];
	__le32 id, pad;
	__le64 timestamp;
	u8 valid, unused[3];
	__le32 power, mips[2], mpps[2];
	__le64 bw;
	__le32 usage, pad2, latency;
	u8 process[20];
	__le32 island, reserved[6], pad3;
};

struct uke_sleep_reply {
	__le32 size, version, feature, pad;
	u8 update, unused[7];
	__le64 timestamp;
	struct uke_sleep_client client[UKE_SLEEP_CLIENTS];
	__le32 mips, mpps, clock, kfactor;
	__le64 bandwidth[4];
	__le32 ddr_latency, snoc_latency, ahb[2], latency, reserved[6], pad2;
	u8 result, pad3[3];
	__le32 count, revision, reserved2[8], pad4;
};

static_assert(sizeof(struct uke_sleep_client) == 136);
static_assert(sizeof(struct uke_sleep_reply) == 2352);

struct uke_sleep {
	spinlock_t lock;
	struct mutex read_lock;
	struct completion done;
	u32 version, generation, bad, late;
	bool pending, expired;
	int result;
	u32 count, revision, mips, mpps, clock, latency;
	u64 timestamp;
};

static int uke_sleep_rx(struct rpmsg_device *rp, void *data, int len, void *priv, u32 src)
{
	struct uke_sleep *m = dev_get_drvdata(&rp->dev);
	const struct uke_sleep_reply *r = data;
	unsigned long flags;
	u32 feature, version;

	if (!m)
		return -ENODEV;
	spin_lock_irqsave(&m->lock, flags);
	if (!data || len != sizeof(*r) || get_unaligned_le32(&r->size) != len) {
		m->bad++;
		goto out;
	}
	feature = get_unaligned_le32(&r->feature);
	version = get_unaligned_le32(&r->version);
	if (feature == UKE_SLEEP_HELLO) {
		m->generation++;
		m->version = version;
		if (m->pending) {
			m->result = -ECONNRESET;
			m->expired = true;
			goto finish;
		}
		goto out;
	}
	if (feature != UKE_SLEEP_DSPPM)
		goto out;
	if (!m->pending) {
		m->late++;
		goto out;
	}
	/*
	 * Uke Global 304 advertises v2 in HELLO but returns zero in the
	 * DSPPM header for revision 1. Keep the negotiated v2 and exact
	 * layout checks. A zero header alone does not establish support.
	 */
	if ((version != m->version &&
	     (version || m->version != UKE_SLEEP_VERSION ||
	      get_unaligned_le32(&r->revision) != 1)) ||
	    r->result != 1 ||
	    get_unaligned_le32(&r->count) > UKE_SLEEP_CLIENTS) {
		m->bad++;
		m->result = -EPROTO;
		goto finish;
	}
	m->count = get_unaligned_le32(&r->count);
	m->revision = get_unaligned_le32(&r->revision);
	m->timestamp = get_unaligned_le64(&r->timestamp);
	m->mips = get_unaligned_le32(&r->mips);
	m->mpps = get_unaligned_le32(&r->mpps);
	m->clock = get_unaligned_le32(&r->clock);
	m->latency = get_unaligned_le32(&r->latency);
	m->result = 0;
finish:
	m->pending = false;
	complete(&m->done);
out:
	spin_unlock_irqrestore(&m->lock, flags);
	return 0;
}

static ssize_t sleepmon_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uke_sleep *m = dev_get_drvdata(dev);
	unsigned long flags;
	ssize_t n;

	spin_lock_irqsave(&m->lock, flags);
	n = sysfs_emit(buf, "version=%u generation=%u invalid=%u late=%u expired=%u\n",
		       m->version, m->generation, m->bad, m->late, m->expired);
	spin_unlock_irqrestore(&m->lock, flags);
	return n;
}
static DEVICE_ATTR_ADMIN_RO(sleepmon_state);

static ssize_t dsppm_summary_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct rpmsg_device *rp = container_of(dev, struct rpmsg_device, dev);
	struct uke_sleep *m = dev_get_drvdata(dev);
	__le32 request[] = { cpu_to_le32(16), cpu_to_le32(UKE_SLEEP_VERSION),
			     cpu_to_le32(UKE_SLEEP_DSPPM), cpu_to_le32(1) };
	unsigned long flags;
	ssize_t ret;

	if (!mutex_trylock(&m->read_lock))
		return -EBUSY;
	spin_lock_irqsave(&m->lock, flags);
	if (m->version != UKE_SLEEP_VERSION || m->expired) {
		ret = m->expired ? -ESTALE : -EOPNOTSUPP;
		goto out;
	}
	reinit_completion(&m->done);
	m->pending = true;
	spin_unlock_irqrestore(&m->lock, flags);
	ret = rpmsg_trysend(rp->ept, request, sizeof(request));
	if (!ret)
		wait_for_completion_timeout(&m->done, msecs_to_jiffies(500));
	spin_lock_irqsave(&m->lock, flags);
	if (m->pending) {
		m->pending = false;
		/* No transaction ID. Never attribute a late reply to another read. */
		if (!ret) {
			m->expired = true;
			ret = -ETIMEDOUT;
		}
	} else if (!ret) {
		ret = m->result;
		if (!ret)
			ret = sysfs_emit(buf,
				"generation=%u revision=%u timestamp=%llu clients=%u mips=%u mpps=%u clock_raw=%u latency_raw=%u\n",
				m->generation, m->revision, m->timestamp, m->count,
				m->mips, m->mpps, m->clock, m->latency);
	}
out:
	spin_unlock_irqrestore(&m->lock, flags);
	mutex_unlock(&m->read_lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(dsppm_summary);

static struct attribute *uke_sleep_attrs[] = {
	&dev_attr_sleepmon_state.attr, &dev_attr_dsppm_summary.attr, NULL,
};
ATTRIBUTE_GROUPS(uke_sleep);

static int uke_sleep_probe(struct rpmsg_device *rp)
{
	struct uke_sleep *m;

	if (!of_machine_is_compatible("xiaomi,uke") || !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	m = devm_kzalloc(&rp->dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	spin_lock_init(&m->lock);
	mutex_init(&m->read_lock);
	init_completion(&m->done);
	dev_set_drvdata(&rp->dev, m);
	return 0;
}

static const struct rpmsg_device_id uke_sleep_ids[] = {
	{ .name = "sleepmonglink-apps-adsp" }, {}
};
MODULE_DEVICE_TABLE(rpmsg, uke_sleep_ids);

static struct rpmsg_driver uke_sleep_driver = {
	.drv = {
		.name = "uke-sleepmon",
		.dev_groups = uke_sleep_groups,
	},
	.id_table = uke_sleep_ids,
	.probe = uke_sleep_probe,
	.callback = uke_sleep_rx,
};
module_rpmsg_driver(uke_sleep_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Uke ADSP sleep monitor summary");
