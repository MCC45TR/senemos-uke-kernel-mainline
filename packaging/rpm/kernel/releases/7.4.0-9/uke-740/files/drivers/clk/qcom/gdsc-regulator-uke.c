// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2016-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022-2024, Qualcomm Innovation Center, Inc. All rights reserved.
 *
 * Minimal regulator-facing GDSC driver for Xiaomi Uke.
 *
 * Derived from Xiaomi's public gdsc-regulator.c.  The Uke USB controller
 * only uses the GDSCR/CFG_GDSCR state machine and its CX parent supply;
 * downstream mailbox, reset, clock, interconnect and debug extensions are
 * deliberately not registered here.
 */

#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/regulator/of_regulator.h>
#include <linux/regulator/proxy-consumer.h>

#define GDSCR_SW_COLLAPSE	BIT(0)
#define GDSCR_HW_CONTROL	BIT(1)
#define GDSCR_SW_OVERRIDE	BIT(2)
#define GDSCR_RETAIN_FF		BIT(11)
#define CFG_GDSCR			0x4
#define CFG_GDSCR_POWER_DOWN	BIT(15)
#define CFG_GDSCR_POWER_UP	BIT(16)
#define GDSC_TIMEOUT_US		1500

struct uke_gdsc {
	struct regulator_desc desc;
	struct regulator_dev *rdev;
	struct regmap *regmap;
	u32 reg;
	struct regulator *parent;
	bool retain_regs;
	bool parent_on;
	int power_error;
};

/* GCC owns the containing register window. Never reserve/map it twice. */
static int uke_gdsc_get_regmap(struct platform_device *pdev,
			      struct uke_gdsc *gdsc)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct platform_device *gcc;
	struct resource *res, *window;
	int ret = 0;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || resource_size(res) != 8)
		return -EINVAL;
	if (of_device_is_compatible(dev->of_node, "qcom,sm7675-usb-gdsc")) {
		if (res->start != 0x139004)
			return -EINVAL;
	} else if (of_device_is_compatible(dev->of_node, "qcom,sm7675-usb-phy-gdsc")) {
		if (res->start != 0x150018)
			return -EINVAL;
	} else if (res->start != 0x177004 && res->start != 0x19e000) {
		return -EINVAL;
	}

	np = of_parse_phandle(dev->of_node, "qcom,clock-controller", 0);
	if (!np)
		return dev_err_probe(dev, -EINVAL, "missing GCC regmap owner\n");
	if (!of_device_is_compatible(np, "qcom,cliffs-gcc")) {
		of_node_put(np);
		return -EINVAL;
	}
	gcc = of_find_device_by_node(np);
	of_node_put(np);
	if (!gcc)
		return -EPROBE_DEFER;
	if (!device_is_bound(&gcc->dev)) {
		ret = -EPROBE_DEFER;
		goto put_gcc;
	}
	window = platform_get_resource(gcc, IORESOURCE_MEM, 0);
	if (!window || window->start != 0x100000 ||
	    res->start < window->start || res->end > window->end) {
		ret = -EINVAL;
		goto put_gcc;
	}
	gdsc->regmap = dev_get_regmap(&gcc->dev, NULL);
	if (!gdsc->regmap) {
		ret = -EPROBE_DEFER;
		goto put_gcc;
	}
	if (!device_link_add(dev, &gcc->dev, DL_FLAG_AUTOREMOVE_CONSUMER)) {
		ret = -ENOMEM;
		goto put_gcc;
	}
	gdsc->reg = res->start - window->start;
put_gcc:
	put_device(&gcc->dev);
	return ret;
}

static int uke_gdsc_poll(struct uke_gdsc *gdsc, bool on)
{
	u32 val;
	int ret;

	ret = regmap_read_poll_timeout(gdsc->regmap, gdsc->reg + CFG_GDSCR, val,
				on ? val & CFG_GDSCR_POWER_UP :
				     val & CFG_GDSCR_POWER_DOWN,
				     1, GDSC_TIMEOUT_US);
	return ret;
}

static int uke_gdsc_parent_enable(struct uke_gdsc *gdsc)
{
	int ret;

	if (gdsc->parent_on)
		return 0;
	ret = regulator_enable(gdsc->parent);
	if (!ret)
		gdsc->parent_on = true;
	return ret;
}

static int uke_gdsc_parent_disable(struct uke_gdsc *gdsc)
{
	int ret;

	if (!gdsc->parent_on)
		return 0;
	ret = regulator_disable(gdsc->parent);
	if (!ret)
		gdsc->parent_on = false;
	return ret;
}

static int uke_gdsc_enable(struct regulator_dev *rdev)
{
	struct uke_gdsc *gdsc = rdev_get_drvdata(rdev);
	u32 val;
	int ret;

	if (gdsc->power_error)
		return gdsc->power_error;
	ret = uke_gdsc_parent_enable(gdsc);
	if (ret)
		return ret;
	ret = regmap_read(gdsc->regmap, gdsc->reg, &val);
	if (ret)
		goto uncertain;
	if (val & GDSCR_HW_CONTROL)
		return -EBUSY;

	ret = regmap_clear_bits(gdsc->regmap, gdsc->reg, GDSCR_SW_COLLAPSE);
	if (ret)
		goto uncertain;
	/* Xiaomi: allow eight XO cycles before reading completion. */
	mb();
	udelay(1);
	ret = uke_gdsc_poll(gdsc, true);
	if (ret)
		goto uncertain;

	if (gdsc->retain_regs) {
		ret = regmap_set_bits(gdsc->regmap, gdsc->reg, GDSCR_RETAIN_FF);
		if (ret)
			goto uncertain;
	}
	/* Clock re-enable / memory power-up, then staggered memory power-up. */
	udelay(1);
	udelay(1);
	return 0;

uncertain:
	/* Do not drop CX or retry transitions after an ambiguous hardware error. */
	gdsc->power_error = ret;
	return ret;
}

static int uke_gdsc_disable(struct regulator_dev *rdev)
{
	struct uke_gdsc *gdsc = rdev_get_drvdata(rdev);
	int ret;

	if (gdsc->power_error)
		return gdsc->power_error;
	/* Xiaomi: staggered memory power-down before asserting collapse. */
	udelay(1);
	ret = regmap_set_bits(gdsc->regmap, gdsc->reg, GDSCR_SW_COLLAPSE);
	if (ret)
		goto uncertain;
	/* Complete the collapse write before waiting eight XO cycles. */
	mb();
	udelay(1);
	ret = uke_gdsc_poll(gdsc, false);
	if (ret)
		goto uncertain;
	return uke_gdsc_parent_disable(gdsc);

uncertain:
	gdsc->power_error = ret;
	return ret;
}

static int uke_gdsc_is_enabled(struct regulator_dev *rdev)
{
	struct uke_gdsc *gdsc = rdev_get_drvdata(rdev);
	u32 val;
	int ret;

	ret = regmap_read(gdsc->regmap, gdsc->reg + CFG_GDSCR, &val);
	if (ret)
		return ret;
	return !!(val & CFG_GDSCR_POWER_UP);
}

static const struct regulator_ops uke_gdsc_ops = {
	.enable = uke_gdsc_enable,
	.disable = uke_gdsc_disable,
	.is_enabled = uke_gdsc_is_enabled,
};

/* A failed probe must not power down a live or indeterminate domain. */
static void uke_gdsc_put_parent(void *data)
{
	struct uke_gdsc *gdsc = data;

	if (gdsc->parent_on) {
		pr_err("Uke GDSC: retaining CX handle/vote for live or uncertain domain\n");
		return;
	}
	regulator_put(gdsc->parent);
}

static int uke_gdsc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct regulator_config config = {};
	struct regulator_init_data *init_data;
	struct uke_gdsc *gdsc;
	u32 val;
	int ret;

	gdsc = devm_kzalloc(dev, sizeof(*gdsc), GFP_KERNEL);
	if (!gdsc)
		return -ENOMEM;

	ret = uke_gdsc_get_regmap(pdev, gdsc);
	if (ret)
		return dev_err_probe(dev, ret, "failed to acquire GCC GDSC regmap\n");

	gdsc->parent = regulator_get(dev, "parent");
	if (IS_ERR(gdsc->parent))
		return dev_err_probe(dev, PTR_ERR(gdsc->parent),
					 "failed to get GDSC parent supply\n");
	ret = devm_add_action_or_reset(dev, uke_gdsc_put_parent, gdsc);
	if (ret)
		return ret;
	gdsc->retain_regs = device_property_read_bool(dev, "qcom,retain-regs");

	init_data = of_get_regulator_init_data(dev, dev->of_node, &gdsc->desc);
	if (!init_data)
		return -EINVAL;
	gdsc->desc.name = init_data->constraints.name;
	gdsc->desc.ops = &uke_gdsc_ops;
	gdsc->desc.type = REGULATOR_VOLTAGE;
	gdsc->desc.owner = THIS_MODULE;

	/* Preserve the firmware collapse state while selecting the SW sequencer. */
	ret = uke_gdsc_parent_enable(gdsc);
	if (ret)
		return ret;
	ret = regmap_clear_bits(gdsc->regmap, gdsc->reg,
				GDSCR_HW_CONTROL | GDSCR_SW_OVERRIDE);
	if (ret)
		goto release_parent;
	/* Finish selecting the hardware sequencer before checking boot state. */
	mb();
	ret = regmap_read(gdsc->regmap, gdsc->reg, &val);
	if (ret)
		goto release_parent;
	ret = uke_gdsc_poll(gdsc, !(val & GDSCR_SW_COLLAPSE));
	if (ret)
		goto release_parent;
	/* A firmware-enabled domain needs a parent vote even before first use. */
	if (val & GDSCR_SW_COLLAPSE) {
		ret = uke_gdsc_parent_disable(gdsc);
		if (ret)
			goto release_parent;
	} else if (gdsc->retain_regs) {
		ret = regmap_set_bits(gdsc->regmap, gdsc->reg, GDSCR_RETAIN_FF);
		if (ret)
			goto release_parent;
	}

	config.dev = dev;
	config.init_data = init_data;
	config.driver_data = gdsc;
	config.of_node = dev->of_node;
	gdsc->rdev = devm_regulator_register(dev, &gdsc->desc, &config);
	if (IS_ERR(gdsc->rdev)) {
		ret = PTR_ERR(gdsc->rdev);
		goto release_parent;
	}

	ret = devm_regulator_proxy_consumer_register(dev, dev->of_node);
	if (ret)
		goto release_parent;
	platform_set_drvdata(pdev, gdsc);
	return 0;

release_parent:
	/* Release only after positively observing a collapsed domain. */
	if (!gdsc->power_error &&
	    !regmap_read(gdsc->regmap, gdsc->reg, &val) &&
	    (val & GDSCR_SW_COLLAPSE) && !uke_gdsc_poll(gdsc, false))
		uke_gdsc_parent_disable(gdsc);
	return ret;
}

static const struct of_device_id uke_gdsc_of_match[] = {
	{ .compatible = "qcom,sm7675-usb-gdsc" },
	{ .compatible = "qcom,sm7675-usb-phy-gdsc" },
	/* OEM UFS domains use the same GDSCR/CFG_GDSCR state machine. */
	{ .compatible = "qcom,sm7675-ufs-gdsc" },
	{ }
};
MODULE_DEVICE_TABLE(of, uke_gdsc_of_match);

static struct platform_driver uke_gdsc_driver = {
	.probe = uke_gdsc_probe,
	.driver = {
		.name = "qcom-uke-usb-gdsc",
		.suppress_bind_attrs = true,
		.of_match_table = uke_gdsc_of_match,
		.sync_state = regulator_proxy_consumer_sync_state,
	},
};
module_platform_driver(uke_gdsc_driver);

MODULE_DESCRIPTION("Xiaomi Uke USB GDSC regulator");
MODULE_LICENSE("GPL");
