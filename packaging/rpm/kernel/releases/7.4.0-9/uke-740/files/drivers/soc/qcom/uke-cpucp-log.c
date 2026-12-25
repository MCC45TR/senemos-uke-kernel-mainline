// SPDX-License-Identifier: GPL-2.0-only
/*
 * CPUCP log buffer protocol from the Qualcomm downstream cpucp_log driver.
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022-2023 Qualcomm Innovation Center, Inc. All rights reserved.
 */
#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/mailbox_client.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#include "uke-cpucp-log-window.h"

#define CREATE_TRACE_POINTS
#include <trace/events/uke_cpucp_log.h>

#define UKE_CPUCP_LOG_CHANNEL 1
#define UKE_CPUCP_LOG_CHUNK_BYTES 512U

struct uke_cpucp_log {
	void __iomem *banks[2];
	struct mbox_client client;
	struct mbox_chan *channel;
	struct mutex capture_lock;
	struct work_struct publish;
	atomic_t busy;
	atomic64_t notifications;
	atomic64_t dropped;
	u8 *sample;
	u64 sequence;
	u64 boottime_ns;
	u32 length;
};

static void uke_cpucp_log_publish(struct work_struct *work)
{
	struct uke_cpucp_log *log = container_of(work, struct uke_cpucp_log, publish);
	u32 offset = 0;

	while (offset < log->length && trace_uke_cpucp_log_chunk_enabled()) {
		u32 count = min(UKE_CPUCP_LOG_CHUNK_BYTES, log->length - offset);

		trace_uke_cpucp_log_chunk(log->sequence, log->boottime_ns,
					  offset, log->length,
					  log->sample + offset, count);
		offset += count;
	}
	if (offset < log->length)
		atomic64_inc(&log->dropped);
	atomic_set_release(&log->busy, 0);
}

static void uke_cpucp_log_receive(struct mbox_client *client, void *message)
{
	struct uke_cpucp_log *log = container_of(client, struct uke_cpucp_log, client);
	struct uke_cpucp_log_window window;
	u64 sequence;
	u32 marker;

	sequence = atomic64_inc_return(&log->notifications);
	if (!trace_uke_cpucp_log_chunk_enabled()) {
		atomic64_inc(&log->dropped);
		return;
	}
	if (atomic_cmpxchg_acquire(&log->busy, 0, 1)) {
		atomic64_inc(&log->dropped);
		return;
	}

	log->boottime_ns = ktime_get_boottime_ns();
	marker = readl(log->banks[0]);
	if (uke_cpucp_log_window(marker, &window))
		goto drop;
	memcpy_fromio(log->sample, log->banks[window.bank] + window.offset,
		      window.length);
	if (marker != readl(log->banks[0]))
		goto drop;

	log->length = window.length;
	log->sequence = sequence;
	schedule_work(&log->publish);
	return;

drop:
	atomic64_inc(&log->dropped);
	atomic_set_release(&log->busy, 0);
}

static void uke_cpucp_log_stop(struct uke_cpucp_log *log)
{
	if (!log->channel)
		return;

	/* The Uke mailbox waits for its IRQ handler when releasing a channel. */
	mbox_free_channel(log->channel);
	log->channel = NULL;
	flush_work(&log->publish);
	kvfree(log->sample);
	log->sample = NULL;
}

static ssize_t capture_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct uke_cpucp_log *log = dev_get_drvdata(dev);
	bool active;

	mutex_lock(&log->capture_lock);
	active = !!log->channel;
	mutex_unlock(&log->capture_lock);
	return sysfs_emit(buf, "%u\n", active);
}

static ssize_t capture_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct uke_cpucp_log *log = dev_get_drvdata(dev);
	int ret;
	bool capture;

	ret = kstrtobool(buf, &capture);
	if (ret)
		return ret;

	mutex_lock(&log->capture_lock);
	if (!capture) {
		uke_cpucp_log_stop(log);
		goto out;
	}
	if (log->channel)
		goto out;
	if (!trace_uke_cpucp_log_chunk_enabled()) {
		ret = -EAGAIN;
		goto out;
	}
	log->sample = kvmalloc(UKE_CPUCP_LOG_BANK_BYTES, GFP_KERNEL);
	if (!log->sample) {
		ret = -ENOMEM;
		goto out;
	}
	log->channel = mbox_request_channel(&log->client, 0);
	if (IS_ERR(log->channel)) {
		ret = PTR_ERR(log->channel);
		log->channel = NULL;
		kvfree(log->sample);
		log->sample = NULL;
	}
out:
	mutex_unlock(&log->capture_lock);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_RW(capture);

static ssize_t log_counts_show(struct device *dev, struct device_attribute *attr,
			       char *buf)
{
	struct uke_cpucp_log *log = dev_get_drvdata(dev);

	return sysfs_emit(buf, "notifications=%lld dropped=%lld\n",
			  atomic64_read(&log->notifications), atomic64_read(&log->dropped));
}
static DEVICE_ATTR_RO(log_counts);

static struct attribute *uke_cpucp_log_attrs[] = {
	&dev_attr_capture.attr,
	&dev_attr_log_counts.attr,
	NULL,
};
ATTRIBUTE_GROUPS(uke_cpucp_log);

static int uke_cpucp_log_probe(struct platform_device *pdev)
{
	static const resource_size_t addresses[] = { 0xd8040000, 0xd8050000 };
	struct device *dev = &pdev->dev;
	struct of_phandle_args channel;
	struct uke_cpucp_log *log;
	struct resource *resource;
	bool valid;
	int ret, index;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	if (of_count_phandle_with_args(dev->of_node, "mboxes", "#mbox-cells") != 1)
		return -EINVAL;
	ret = of_parse_phandle_with_args(dev->of_node, "mboxes", "#mbox-cells", 0,
					 &channel);
	if (ret)
		return ret;
	valid = channel.args_count == 1 && channel.args[0] == UKE_CPUCP_LOG_CHANNEL &&
		of_device_is_compatible(channel.np, "qcom,cpucp");
	of_node_put(channel.np);
	if (!valid || platform_get_resource(pdev, IORESOURCE_MEM, ARRAY_SIZE(addresses)))
		return -EINVAL;

	log = devm_kzalloc(dev, sizeof(*log), GFP_KERNEL);
	if (!log)
		return -ENOMEM;
	for (index = 0; index < ARRAY_SIZE(addresses); index++) {
		resource = platform_get_resource(pdev, IORESOURCE_MEM, index);
		if (!resource || resource->start != addresses[index] ||
		    resource_size(resource) != UKE_CPUCP_LOG_BANK_BYTES)
			return dev_err_probe(dev, -EINVAL, "unexpected CPUCP log bank %d\n", index);
		log->banks[index] = devm_ioremap_resource(dev, resource);
		if (IS_ERR(log->banks[index]))
			return PTR_ERR(log->banks[index]);
	}

	mutex_init(&log->capture_lock);
	INIT_WORK(&log->publish, uke_cpucp_log_publish);
	log->client.dev = dev;
	log->client.rx_callback = uke_cpucp_log_receive;
	platform_set_drvdata(pdev, log);
	return 0;
}

static void uke_cpucp_log_remove(struct platform_device *pdev)
{
	struct uke_cpucp_log *log = platform_get_drvdata(pdev);

	mutex_lock(&log->capture_lock);
	uke_cpucp_log_stop(log);
	mutex_unlock(&log->capture_lock);
}

static const struct of_device_id uke_cpucp_log_match[] = {
	{ .compatible = "qcom,cpucp-log" },
	{ }
};
MODULE_DEVICE_TABLE(of, uke_cpucp_log_match);

static struct platform_driver uke_cpucp_log_driver = {
	.probe = uke_cpucp_log_probe,
	.remove = uke_cpucp_log_remove,
	.driver = {
		.name = "uke-cpucp-log",
		.of_match_table = uke_cpucp_log_match,
		.dev_groups = uke_cpucp_log_groups,
	},
};
module_platform_driver(uke_cpucp_log_driver);

MODULE_DESCRIPTION("POCO Pad X1 CPUCP firmware log receiver");
MODULE_LICENSE("GPL");
