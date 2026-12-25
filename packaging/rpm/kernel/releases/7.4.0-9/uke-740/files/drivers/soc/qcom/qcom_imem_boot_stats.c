// SPDX-License-Identifier: GPL-2.0-only
/* Read-only snapshot of the Cliffs bootloader timing record on Xiaomi Uke. */

#include <linux/device.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/limits.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/sysfs.h>
#include <linux/time64.h>

#define UKE_IMEM_STATS_OFFSET 0x6b0
#define UKE_IMEM_STATS_SIZE 0x20

struct qcom_boot_stats {
	u32 clock_hz;
	u32 loader_start;
	u32 loader_end;
	u32 kernel_start;
	u32 kernel_end;
};

static bool qcom_boot_stats_valid_interval(u32 start, u32 end)
{
	return start < end && end != U32_MAX;
}

static bool qcom_boot_stats_has_kernel_load(const struct qcom_boot_stats *stats)
{
	return stats->kernel_start &&
	       qcom_boot_stats_valid_interval(stats->kernel_start, stats->kernel_end) &&
	       stats->kernel_start >= stats->loader_start &&
	       stats->kernel_end <= stats->loader_end;
}

static u64 qcom_boot_stats_duration_us(u32 start, u32 end, u32 clock_hz)
{
	return div_u64((u64)(end - start) * USEC_PER_SEC, clock_hz);
}

static ssize_t clock_frequency_hz_show(struct device *dev,
				       struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", stats->clock_hz);
}
static DEVICE_ATTR_RO(clock_frequency_hz);

static ssize_t bootloader_start_ticks_show(struct device *dev,
					   struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", stats->loader_start);
}
static DEVICE_ATTR_RO(bootloader_start_ticks);

static ssize_t bootloader_end_ticks_show(struct device *dev,
					 struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", stats->loader_end);
}
static DEVICE_ATTR_RO(bootloader_end_ticks);

static ssize_t kernel_load_start_ticks_show(struct device *dev,
					    struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	if (!qcom_boot_stats_has_kernel_load(stats))
		return -ENODATA;

	return sysfs_emit(buf, "%u\n", stats->kernel_start);
}
static DEVICE_ATTR_RO(kernel_load_start_ticks);

static ssize_t kernel_load_end_ticks_show(struct device *dev,
					  struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	if (!qcom_boot_stats_has_kernel_load(stats))
		return -ENODATA;

	return sysfs_emit(buf, "%u\n", stats->kernel_end);
}
static DEVICE_ATTR_RO(kernel_load_end_ticks);

static ssize_t bootloader_duration_us_show(struct device *dev,
					   struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%llu\n", qcom_boot_stats_duration_us(stats->loader_start,
								   stats->loader_end,
								   stats->clock_hz));
}
static DEVICE_ATTR_RO(bootloader_duration_us);

static ssize_t kernel_load_duration_us_show(struct device *dev,
					    struct device_attribute *attr, char *buf)
{
	const struct qcom_boot_stats *stats = dev_get_drvdata(dev);

	if (!qcom_boot_stats_has_kernel_load(stats))
		return -ENODATA;

	return sysfs_emit(buf, "%llu\n", qcom_boot_stats_duration_us(stats->kernel_start,
								   stats->kernel_end,
								   stats->clock_hz));
}
static DEVICE_ATTR_RO(kernel_load_duration_us);

static struct attribute *qcom_boot_stats_attrs[] = {
	&dev_attr_clock_frequency_hz.attr,
	&dev_attr_bootloader_start_ticks.attr,
	&dev_attr_bootloader_end_ticks.attr,
	&dev_attr_bootloader_duration_us.attr,
	&dev_attr_kernel_load_start_ticks.attr,
	&dev_attr_kernel_load_end_ticks.attr,
	&dev_attr_kernel_load_duration_us.attr,
	NULL,
};

static const struct attribute_group qcom_boot_stats_group = {
	.name = "boot_stats",
	.attrs = qcom_boot_stats_attrs,
};

static int qcom_boot_stats_clock_rate(u32 *rate)
{
	struct device_node *timer;
	int ret;

	timer = of_find_compatible_node(NULL, NULL, "qcom,mpm2-sleep-counter");
	if (!timer)
		return -ENODEV;

	ret = of_property_read_u32(timer, "clock-frequency", rate);
	of_node_put(timer);
	if (ret)
		return ret;

	return *rate ? 0 : -EINVAL;
}

static int qcom_boot_stats_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *record;
	struct qcom_boot_stats *stats;
	struct resource *imem, region;
	void __iomem *base;
	int ret;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;

	imem = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!imem)
		return -ENODEV;

	record = of_get_compatible_child(dev->of_node, "qcom,msm-imem-boot_stats");
	if (!record)
		return -ENODEV;

	ret = of_address_to_resource(record, 0, &region);
	of_node_put(record);
	if (ret)
		return ret;
	if (!resource_contains(imem, &region) ||
	    region.start - imem->start != UKE_IMEM_STATS_OFFSET ||
	    resource_size(&region) != UKE_IMEM_STATS_SIZE)
		return dev_err_probe(dev, -EINVAL, "Invalid Uke IMEM boot statistics range\n");

	stats = devm_kzalloc(dev, sizeof(*stats), GFP_KERNEL);
	if (!stats)
		return -ENOMEM;

	ret = qcom_boot_stats_clock_rate(&stats->clock_hz);
	if (ret)
		return dev_err_probe(dev, ret, "Boot statistics clock frequency unavailable\n");

	base = devm_ioremap_resource(dev, &region);
	if (IS_ERR(base))
		return PTR_ERR(base);

	stats->loader_start = readl_relaxed(base);
	stats->loader_end = readl_relaxed(base + 0x4);
	stats->kernel_start = readl_relaxed(base + 0x8);
	stats->kernel_end = readl_relaxed(base + 0xc);
	devm_iounmap(dev, base);
	devm_release_mem_region(dev, region.start, resource_size(&region));
	if (!qcom_boot_stats_valid_interval(stats->loader_start, stats->loader_end))
		return dev_err_probe(dev, -ENODATA, "Valid bootloader timing unavailable\n");

	platform_set_drvdata(pdev, stats);
	return devm_device_add_group(dev, &qcom_boot_stats_group);
}

static const struct of_device_id qcom_boot_stats_match[] = {
	{ .compatible = "qcom,msm-imem" },
	{ }
};
MODULE_DEVICE_TABLE(of, qcom_boot_stats_match);

static struct platform_driver qcom_boot_stats_driver = {
	.probe = qcom_boot_stats_probe,
	.driver = {
		.name = "qcom-imem-boot-stats",
		.of_match_table = qcom_boot_stats_match,
	},
};
module_platform_driver(qcom_boot_stats_driver);

MODULE_DESCRIPTION("Xiaomi Uke IMEM boot statistics");
MODULE_LICENSE("GPL");
