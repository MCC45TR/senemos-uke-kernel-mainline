// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi Uke CDSP latency requests. Protocol reference: Qualcomm GPL
 * cdsprm.c in MiCode uke-v-oss 5712080a, sysmon_msg and process_rm_request.
 * Board contract: qcom/cliffs.dtsi 94c84aeb. No remote boot, frequency,
 * voltage, NPU, VTCM or thermal policy changes.
 */
#include <linux/cpu.h>
#include <linux/hrtimer.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pm_qos.h>
#include <linux/rpmsg.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <clocksource/arm_arch_timer.h>

#define UKE_RM_CHANNEL "cdsprmglink-apps-dsp"
#define UKE_RM_RATE 19200000U
#define UKE_RM_LATENCY 70
#define UKE_RM_TICKS (20 * (UKE_RM_RATE / 1000))
#define UKE_RM_DEFAULT PM_QOS_RESUME_LATENCY_DEFAULT_VALUE

struct uke_rm {
	struct rpmsg_device *rpdev;
	struct dev_pm_qos_request votes[3];
	struct work_struct work;
	struct hrtimer timer;
	u64 deadline;
	bool active;
};

/* The transport may dispatch before probe or during remove. Publish the
 * only fitted endpoint after all requests exist, and detach before drain.
 */
static DEFINE_SPINLOCK(uke_rm_lock);
static struct uke_rm *uke_rm_bound;

static u64 uke_rm_remaining(u64 deadline, u64 now)
{
	if (deadline <= now || deadline - now >= UKE_RM_TICKS)
		return 0;
	return deadline - now;
}

static bool uke_rm_decode(const u8 *msg, int len, u64 now, u64 *deadline)
{
	u64 end;

	/* Only the fixed, little-endian v1 resource message. */
	if (!msg || len != 20 || get_unaligned_le32(msg) != 2 ||
	    get_unaligned_le32(msg + 16) != 20)
		return false;

	switch (get_unaligned_le32(msg + 4)) {
	case 1:
		end = get_unaligned_le64(msg + 8);
		*deadline = uke_rm_remaining(end, now) ? end : 0;
		return true;
	case 2:
		*deadline = 0;
		return true;
	default:
		return false;
	}
}

static int uke_rm_rx(struct rpmsg_device *rpdev, void *data, int len, void *priv, u32 src)
{
	struct uke_rm *rm;
	unsigned long flags;
	u64 end;

	if (!uke_rm_decode(data, len, arch_timer_read_counter(), &end))
		return 0;
	spin_lock_irqsave(&uke_rm_lock, flags);
	rm = uke_rm_bound;
	if (rm && rm->rpdev == rpdev && rm->deadline != end) {
		rm->deadline = end;
		queue_work(system_highpri_wq, &rm->work);
	}
	spin_unlock_irqrestore(&uke_rm_lock, flags);
	return 0;
}

static enum hrtimer_restart uke_rm_expire(struct hrtimer *timer)
{
	struct uke_rm *rm = container_of(timer, struct uke_rm, timer);
	unsigned long flags;

	spin_lock_irqsave(&uke_rm_lock, flags);
	if (uke_rm_bound == rm)
		queue_work(system_highpri_wq, &rm->work);
	spin_unlock_irqrestore(&uke_rm_lock, flags);
	return HRTIMER_NORESTART;
}

static void uke_rm_vote(struct uke_rm *rm, bool enable)
{
	int i, ret;

	if (enable == rm->active)
		return;
	for (i = 0; i < ARRAY_SIZE(rm->votes); i++) {
		ret = dev_pm_qos_update_request(&rm->votes[i],
						enable ? UKE_RM_LATENCY : UKE_RM_DEFAULT);
		if (ret < 0 && enable) {
			dev_warn_ratelimited(&rm->rpdev->dev,
					     "Cannot set CDSP CPU latency: %d\n", ret);
			while (i--)
				dev_pm_qos_update_request(&rm->votes[i], UKE_RM_DEFAULT);
			return;
		}
	}
	rm->active = enable;
}

static void uke_rm_work(struct work_struct *work)
{
	struct uke_rm *rm = container_of(work, struct uke_rm, work);
	unsigned long flags;
	u64 end, ticks;

	hrtimer_cancel(&rm->timer);
	spin_lock_irqsave(&uke_rm_lock, flags);
	end = uke_rm_bound == rm ? rm->deadline : 0;
	spin_unlock_irqrestore(&uke_rm_lock, flags);
	uke_rm_vote(rm, uke_rm_remaining(end, arch_timer_read_counter()) != 0);
	if (!rm->active)
		return;
	ticks = uke_rm_remaining(end, arch_timer_read_counter());
	if (!ticks) {
		uke_rm_vote(rm, false);
		return;
	}
	hrtimer_start(&rm->timer, ns_to_ktime(div_u64(ticks * NSEC_PER_SEC, UKE_RM_RATE)),
		      HRTIMER_MODE_REL);
}

static bool uke_rm_board(struct rpmsg_device *rpdev)
{
	struct device_node *np = rpdev->dev.of_node;
	struct device_node *edge, *remote, *child;
	u32 cores[3], pid, latency, hold;
	bool valid;

	if (!np || strcmp(rpdev->id.name, UKE_RM_CHANNEL) ||
	    !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    arch_timer_get_rate() != UKE_RM_RATE ||
	    of_property_count_strings(np, "qcom,glink-channels") != 1 ||
	    of_property_match_string(np, "qcom,glink-channels", UKE_RM_CHANNEL))
		return false;
	child = of_get_child_by_name(np, "qcom,msm_cdsp_rm");
	if (!child)
		return false;
	edge = of_get_parent(np);
	remote = of_get_parent(edge);
	valid = remote && of_device_is_compatible(remote, "qcom,cliffs-cdsp-pas") &&
		!of_property_match_string(edge, "label", "cdsp") &&
		!of_property_read_u32(edge, "qcom,remote-pid", &pid) && pid == 5 &&
		of_device_is_available(child) &&
		of_device_is_compatible(child, "qcom,msm-cdsp-rm") &&
		of_property_count_u32_elems(child, "qcom,qos-cores") == 3 &&
		!of_property_read_u32_array(child, "qcom,qos-cores", cores, 3) &&
		!cores[0] && cores[1] == 1 && cores[2] == 2 &&
		!of_property_read_u32(child, "qcom,qos-latency-us", &latency) &&
		latency == UKE_RM_LATENCY &&
		!of_property_read_u32(child, "qcom,qos-maxhold-ms", &hold) && hold == 20;
	of_node_put(remote);
	of_node_put(edge);
	of_node_put(child);
	return valid;
}

static int uke_rm_probe(struct rpmsg_device *rpdev)
{
	struct uke_rm *rm;
	struct device *cpu;
	unsigned long flags;
	int i, ret;

	if (!uke_rm_board(rpdev))
		return -ENODEV;
	rm = devm_kzalloc(&rpdev->dev, sizeof(*rm), GFP_KERNEL);
	if (!rm)
		return -ENOMEM;
	rm->rpdev = rpdev;
	INIT_WORK(&rm->work, uke_rm_work);
	hrtimer_setup(&rm->timer, uke_rm_expire, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	for (i = 0; i < ARRAY_SIZE(rm->votes); i++) {
		cpu = get_cpu_device(i);
		if (!cpu) {
			ret = -ENODEV;
			goto undo;
		}
		ret = dev_pm_qos_add_request(cpu, &rm->votes[i],
					     DEV_PM_QOS_RESUME_LATENCY, UKE_RM_DEFAULT);
		if (ret < 0)
			goto undo;
	}
	spin_lock_irqsave(&uke_rm_lock, flags);
	ret = uke_rm_bound ? -EBUSY : 0;
	if (!ret)
		uke_rm_bound = rm;
	spin_unlock_irqrestore(&uke_rm_lock, flags);
	if (!ret)
		return 0;
undo:
	while (i--)
		dev_pm_qos_remove_request(&rm->votes[i]);
	return ret;
}

static void uke_rm_remove(struct rpmsg_device *rpdev)
{
	struct uke_rm *rm;
	unsigned long flags;
	int i;

	spin_lock_irqsave(&uke_rm_lock, flags);
	rm = uke_rm_bound;
	if (!rm || rm->rpdev != rpdev) {
		spin_unlock_irqrestore(&uke_rm_lock, flags);
		return;
	}
	uke_rm_bound = NULL;
	spin_unlock_irqrestore(&uke_rm_lock, flags);
	cancel_work_sync(&rm->work);
	hrtimer_cancel(&rm->timer);
	for (i = 0; i < ARRAY_SIZE(rm->votes); i++)
		dev_pm_qos_remove_request(&rm->votes[i]);
}

static const struct of_device_id uke_rm_match[] = {
	{ .compatible = "qcom,msm-cdsprm-rpmsg" },
	{}
};

static struct rpmsg_driver uke_rm_driver = {
	.drv = {
		.name = "uke-cdsp-latency",
		.of_match_table = uke_rm_match,
	},
	.probe = uke_rm_probe,
	.remove = uke_rm_remove,
	.callback = uke_rm_rx,
};
module_rpmsg_driver(uke_rm_driver);
MODULE_DESCRIPTION("Uke CDSP per-CPU resume latency requests");
MODULE_LICENSE("GPL");
