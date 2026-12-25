/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Uke's dedicated APPS DRV2 fast TCS. Command layout and vote units
 * follow MiCode drivers/soc/qcom/dcvs/{dcvs_fp,dcvs}.c. The native LLCC
 * monitor is the sole consumer. No userspace clock or register interface.
 */
#include <linux/of_platform.h>
#include <linux/unaligned.h>
#include <soc/qcom/cmd-db.h>
#include <soc/qcom/rpmh-uke.h>
#include <dt-bindings/soc/qcom,rpmh-rsc.h>
#include "rpmh-uke-internal.h"

struct uke_fp {
	struct device *dev;
	struct tcs_cmd cmd[2];
	struct mutex lock;
	u32 width, unit, table[6], khz;
	u64 changes, failures;
};

static int uke_fp_encode(const struct uke_fp *fp, u32 khz, u32 *vote)
{
	unsigned int i;
	u64 raw;

	if (!fp->unit || !fp->width)
		return -EINVAL;
	if (khz) {
		for (i = 0; i < ARRAY_SIZE(fp->table); i++)
			if (fp->table[i] == khz)
				break;
		if (i == ARRAY_SIZE(fp->table))
			return -ERANGE;
	}
	raw = div_u64((u64)khz * fp->width, fp->unit);
	if (raw > BCM_TCS_CMD_VOTE_MASK || (khz && !raw))
		return -ERANGE;
	*vote = raw;
	return 0;
}

static int uke_fp_llcc(struct uke_fp *fp, u32 khz)
{
	u32 vote;
	int ret;

	ret = uke_fp_encode(fp, khz, &vote);
	if (ret)
		return ret;
	mutex_lock(&fp->lock);
	if (khz != fp->khz) {
		fp->cmd[1].data = BCM_TCS_CMD(1, 1, 0, vote);
		ret = rpmh_update_fast_path(fp->dev, fp->cmd, ARRAY_SIZE(fp->cmd), BIT(1));
		if (ret) {
			fp->failures++;
		} else {
			fp->khz = khz;
			fp->changes++;
		}
	}
	mutex_unlock(&fp->lock);
	return ret;
}

static ssize_t fast_path_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uke_fp *fp = dev_get_drvdata(dev);
	ssize_t n;

	mutex_lock(&fp->lock);
	n = sysfs_emit(buf, "llcc_khz=%u changes=%llu errors=%llu\n",
		       fp->khz, fp->changes, fp->failures);
	mutex_unlock(&fp->lock);
	return n;
}
static DEVICE_ATTR_RO(fast_path);
static struct attribute *uke_fp_attrs[] = { &dev_attr_fast_path.attr, NULL };
ATTRIBUTE_GROUPS(uke_fp);

static int uke_fp_resource(struct uke_fp *fp, unsigned int index)
{
	const char *prop = index ? "qcom,llcc-bcm-name" : "qcom,ddr-bcm-name";
	const char *name;
	const u8 *data;
	size_t size;

	if (of_property_read_string(fp->dev->of_node, prop, &name) ||
	    strcmp(name, index ? "SH5" : "MC4") ||
	    cmd_db_read_slave_id(name) != CMD_DB_HW_BCM)
		return -ENODEV;
	fp->cmd[index].addr = cmd_db_read_addr(name);
	data = cmd_db_read_aux_data(name, &size);
	if (!fp->cmd[index].addr || IS_ERR_OR_NULL(data) || size != 8 ||
	    !get_unaligned_le32(data) || !get_unaligned_le16(data + 4) ||
	    data[6] != index || data[7])
		return -EINVAL;
	if (index) {
		fp->unit = get_unaligned_le32(data) / 1000;
		fp->width = get_unaligned_le16(data + 4);
	}
	fp->cmd[index].data = BCM_TCS_CMD(1, 1, 0, 0);
	return 0;
}

static int uke_fp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rsc_drv *drv;
	struct tcs_group *tcs;
	struct uke_fp *fp;
	struct device_node *hw, *path, *voter, *table;
	unsigned int i;
	u32 id, val;
	int ret;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") || !dev->parent ||
	    !dev->parent->parent ||
	    !of_device_is_compatible(dev->parent->parent->of_node, "qcom,rpmh-rsc") ||
	    of_property_read_u32(dev->parent->of_node, "qcom,drv-id", &id) || id != 2 ||
	    cmd_db_is_standalone())
		return -ENODEV;
	drv = dev_get_drvdata(dev->parent);
	if (!drv || drv->dev != dev->parent || !drv->initialized ||
	    drv->id != 2 || drv->num_channels != 1)
		return -ENODEV;
	tcs = &drv->ch[0].tcs[FAST_PATH_TCS];
	if (tcs->num_tcs != 1 || tcs->ncpt < 2)
		return -ENODEV;
	fp = devm_kzalloc(dev, sizeof(*fp), GFP_KERNEL);
	if (!fp)
		return -ENOMEM;
	fp->dev = dev;
	mutex_init(&fp->lock);
	for (i = 0; i < ARRAY_SIZE(fp->cmd); i++) {
		ret = uke_fp_resource(fp, i);
		if (ret)
			return ret;
		hw = of_find_node_by_path(i ? "/soc/qcom,dcvs/llcc" : "/soc/qcom,dcvs/ddr");
		if (!hw)
			return -ENODEV;
		path = of_get_child_by_name(hw, "fp");
		table = of_parse_phandle(hw, "qcom,freq-tbl", 0);
		voter = path ? of_parse_phandle(path, "qcom,fp-voter", 0) : NULL;
		if (!of_device_is_available(hw) || !path || !of_device_is_available(path) ||
		    !of_device_is_compatible(path, "qcom,dcvs-path") ||
		    voter != dev->of_node || !table ||
		    of_property_read_u32(path, "qcom,dcvs-path-type", &val) || val != 1)
			ret = -EINVAL;
		if (!ret && i &&
		    (of_property_count_u32_elems(table, "qcom,freq-tbl") != ARRAY_SIZE(fp->table) ||
		     of_property_read_u32_array(table, "qcom,freq-tbl", fp->table,
						ARRAY_SIZE(fp->table))))
			ret = -EINVAL;
		of_node_put(table);
		of_node_put(voter);
		of_node_put(path);
		of_node_put(hw);
		if (ret)
			return ret;
	}
	if (fp->cmd[0].addr == fp->cmd[1].addr)
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(fp->table); i++)
		if (!fp->table[i] || (i && fp->table[i] <= fp->table[i - 1]) ||
		    uke_fp_encode(fp, fp->table[i], &val))
			return -ERANGE;

	/* Match OEM sleep/wake handling. Never trigger an active DDR request
	 * from LLCC demand or substitute a guessed DDR monitor.
	 */
	ret = rpmh_init_fast_path(dev, fp->cmd, ARRAY_SIZE(fp->cmd));
	if (!ret)
		ret = rpmh_write_async(dev, RPMH_SLEEP_STATE, fp->cmd, ARRAY_SIZE(fp->cmd));
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(fp->cmd); i++)
		fp->cmd[i].data = BCM_TCS_CMD(1, 1, 0, 1);
	ret = rpmh_write_async(dev, RPMH_WAKE_ONLY_STATE, fp->cmd, ARRAY_SIZE(fp->cmd));
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(fp->cmd); i++)
		fp->cmd[i].data = BCM_TCS_CMD(1, 1, 0, 0);
	platform_set_drvdata(pdev, fp);
	return 0;
}

static const struct of_device_id uke_fp_match[] = {
	{ .compatible = "qcom,dcvs-fp" }, { }
};
static struct platform_driver uke_fp_driver = {
	.probe = uke_fp_probe,
	.driver = {
		.name = "uke-dcvs-fp",
		.of_match_table = uke_fp_match,
		.dev_groups = uke_fp_groups,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(uke_fp_driver);

/* The APPS controller is built in and the DT is fixed. A consumer link
 * orders teardown. Keep the normal ICC path if no qualified voter binds.
 */
static struct uke_fp *uke_fp_get(struct device *dev)
{
	struct device_node *grp, *path, *voter;
	struct platform_device *supplier;
	struct uke_fp *fp = NULL;

	grp = of_get_child_by_name(dev->of_node, "llcc");
	if (!grp)
		return NULL;
	path = of_parse_phandle(grp, "qcom,sampling-path", 0);
	of_node_put(grp);
	if (!path)
		return NULL;
	if (!of_node_name_eq(path->parent, "llcc") || !of_device_is_available(path)) {
		of_node_put(path);
		return NULL;
	}
	voter = of_parse_phandle(path, "qcom,fp-voter", 0);
	of_node_put(path);
	if (!voter)
		return NULL;
	supplier = of_find_device_by_node(voter);
	of_node_put(voter);
	if (!supplier)
		return NULL;
	if (supplier->dev.driver == &uke_fp_driver.driver &&
	    device_link_add(dev, &supplier->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
		fp = platform_get_drvdata(supplier);
	put_device(&supplier->dev);
	return fp;
}
