// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021-2023, Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/err.h>
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/string.h>
#include <linux/usb/repeater.h>


#define EUSB2_3P0_VOL_MIN			3075000 /* uV */
#define EUSB2_3P0_VOL_MAX			3300000 /* uV */
#define EUSB2_3P0_HPM_LOAD			3500	/* uA */

#define EUSB2_1P8_VOL_MIN			1800000 /* uV */
#define EUSB2_1P8_VOL_MAX			1800000 /* uV */
#define EUSB2_1P8_HPM_LOAD			32000	/* uA */

/* Repeater REVID registers */
#define EUSB2_REVISION1			0x00

/* eUSB2 status registers */
#define EUSB2_RPTR_STATUS		0x08
#define	RPTR_OK				BIT(7)

#define EUSB2_RPTR_INFRA_STATUS		0x09
#define EUSB2_RPTR_DROPOUT_REASON	0x0A

/* eUSB2 control registers */
#define EUSB2_MODE_CTL			0x40
#define HOST_SEL			BIT(1)
#define PERIPH_SEL			BIT(0)

#define EUSB2_USB_HIZ_CTL		0x41
#define HIZ_EN				BIT(7)

#define EUSB2_AUTO_RESUME_EN		0x42
#define AUTO_RESUME_EN			BIT(7)

#define EUSB2_EN_CTL1			0x46
#define EUSB2_RPTR_EN			BIT(7)

/* eUSB2 tuning parameters registers */
#define EUSB2_TUNE_USB2_CROSSOVER	0x50
#define TUNE_USB2_CROSSOVER_MASK	0x07

#define EUSB2_TUNE_IUSB2		0x51
#define TUNE_IUSB2_MASK			0x0F

#define EUSB2_TUNE_RES_FSDIF		0x52
#define TUNE_RES_FSIDF_MASK		0x07

#define EUSB2_TUNE_HSDISC		0x53
#define TUNE_HSDISC_MASK		0x07

#define EUSB2_TUNE_SQUELCH_U		0x54
#define TUNE_SQELCH_U_MASK		0x07

#define EUSB2_TUNE_USB2_SLEW		0x55
#define TUNE_USB2_SLEW_MASK		0x03

#define EUSB2_TUNE_USB2_EQU		0x56
#define TUNE_USB2_EQU_MASK		0x03

#define EUSB2_TUNE_USB2_PREEM		0x57
#define TUNE_USB2_PREEM_MASK		0x07

#define EUSB2_TUNE_USB2_HS_COMP_CUR	0x58
#define TUNE_USB2_HS_COMP_CURRENT_MASK	0x03

#define EUSB2_TUNE_EUSB_SLEW		0x59
#define TUNE_EUSB_SLEW_MASK		0x03

#define EUSB2_TUNE_EUSB_EQU		0x5A
#define TUNE_EUSB_EQU_MASK		0x03

#define EUSB2_TUNE_EUSB_HS_COMP_CUR	0x5B
#define TUNE_EUSB_HS_COMP_CUR_MASK	0x03

/* Force Enable registers */
#define EUSB2_FORCE_EN_5		0xE8
#define F_CLK_19P2M_EN			BIT(6)
#define F_CLK_19P2M_EN_SHIFT		6

#define EUSB2_FORCE_VAL_5		0xED
#define V_CLK_19P2M_EN			BIT(6)
#define V_CLK_19P2M_EN_SHIFT		6

struct eusb2_repeater {
	struct usb_repeater	ur;
	struct regmap		*regmap;
	u16			reg_base;
	struct regulator	*vdd18;
	struct regulator	*vdd3;
	bool			power_enabled;
	int			power_error;

	u32			*param_override_seq;
	u8			param_override_seq_cnt;
	u32			*host_param_override_seq;
	u8			host_param_override_seq_cnt;
};

/* MiCode uke-v-oss: uke-sm8635.dtsi; factory tuning is deliberately excluded. */
static const u32 uke_host_tuning[] = {
	0x00, 0x50, 0x08, 0x51, 0x05, 0x52, 0x07, 0x53,
	0x02, 0x54, 0x01, 0x55, 0x00, 0x56, 0x06, 0x57,
	0x02, 0x58, 0x00, 0x59, 0x03, 0x5a, 0x02, 0x5b,
};

/* Perform one or more register read */
static int eusb2_repeater_reg_read(struct eusb2_repeater *er,
			u8 *read_val, u16 reg_offset, size_t reg_count)
{
	int ret;

	ret = regmap_bulk_read(er->regmap, er->reg_base + reg_offset,
						read_val, reg_count);
	if (ret)
		dev_err(er->ur.dev, "read failed: addr=0x%04x, ret=%d\n",
			er->reg_base + reg_offset, ret);
	return ret;
}

/* Perform multiple registers write using given block of data */
static int eusb2_repeater_bulk_reg_write(struct eusb2_repeater *er,
			u16 reg_offset, const void *write_val, size_t reg_count)
{
	int ret;

	ret = regmap_bulk_write(er->regmap, er->reg_base + reg_offset,
						write_val, reg_count);
	if (ret)
		dev_err(er->ur.dev, "bulk write failed: addr=0x%04x, ret=%d\n",
				er->reg_base + reg_offset, ret);
	return ret;
}

/* Perform specific register write using given byte value */
static inline int eusb2_repeater_reg_write(struct eusb2_repeater *er,
					u16 reg_offset, u8 write_val)
{
	return eusb2_repeater_bulk_reg_write(er, reg_offset, &write_val, 1);
}

/* Update specified register using given bit mask and value */
static int eusb2_repeater_masked_write(struct eusb2_repeater *er,
					u16 reg_offset, u8 mask, u8 write_val)
{
	int ret;

	ret = regmap_update_bits(er->regmap, er->reg_base + reg_offset,
						mask, write_val);
	if (ret)
		dev_err(er->ur.dev, "write failed: addr=0x%04x, ret=%d\n",
				er->reg_base + reg_offset, ret);
	return ret;
}

static int eusb2_repeater_update_seq(struct eusb2_repeater *er,
						u32 *seq, u8 cnt)
{
	int i, ret;

	dev_dbg(er->ur.dev, "param override seq count:%d\n", cnt);
	for (i = 0; i < cnt; i = i+2) {
		dev_dbg(er->ur.dev, "write 0x%02x to 0x%02x\n",
						seq[i], seq[i+1]);
		ret = eusb2_repeater_reg_write(er, seq[i+1], seq[i]);
		if (ret)
			return ret;
	}
	return 0;
}

static int eusb2_repeater_get_version(struct usb_repeater *ur)
{
	struct eusb2_repeater *er = container_of(ur, struct eusb2_repeater, ur);
	u8 reg;
	int ret = eusb2_repeater_reg_read(er, &reg, EUSB2_REVISION1, 1);

	return ret ? ret : reg;
}
static int eusb2_repeater_power_impl(struct eusb2_repeater *er, bool on)
{
	int ret = 0;

	dev_dbg(er->ur.dev, "%s turn %s regulators. power_enabled:%d\n",
			__func__, on ? "on" : "off", er->power_enabled);

	if (er->power_enabled == on) {
		dev_dbg(er->ur.dev, "regulators' regulators are already ON.\n");
		return 0;
	}

	if (!on)
		goto disable_vdd3;

	ret = regulator_set_load(er->vdd18, EUSB2_1P8_HPM_LOAD);
	if (ret < 0) {
		dev_err(er->ur.dev, "Unable to set HPM of vdd18:%d\n", ret);
		goto err_vdd18;
	}

	ret = regulator_set_voltage(er->vdd18, EUSB2_1P8_VOL_MIN,
						EUSB2_1P8_VOL_MAX);
	if (ret) {
		dev_err(er->ur.dev,
				"Unable to set voltage for vdd18:%d\n", ret);
		goto put_vdd18_lpm;
	}

	ret = regulator_enable(er->vdd18);
	if (ret) {
		dev_err(er->ur.dev, "Unable to enable vdd18:%d\n", ret);
		goto unset_vdd18;
	}

	ret = regulator_set_load(er->vdd3, EUSB2_3P0_HPM_LOAD);
	if (ret < 0) {
		dev_err(er->ur.dev, "Unable to set HPM of vdd3:%d\n", ret);
		goto disable_vdd18;
	}

	ret = regulator_set_voltage(er->vdd3, EUSB2_3P0_VOL_MIN,
						EUSB2_3P0_VOL_MAX);
	if (ret) {
		dev_err(er->ur.dev,
				"Unable to set voltage for vdd3:%d\n", ret);
		goto put_vdd3_lpm;
	}

	ret = regulator_enable(er->vdd3);
	if (ret) {
		dev_err(er->ur.dev, "Unable to enable vdd3:%d\n", ret);
		goto unset_vdd3;
	}

	er->power_enabled = true;
	dev_dbg(er->ur.dev, "eUSB2 repeater egulators are turned ON.\n");
	return ret;

disable_vdd3:
	ret = regulator_disable(er->vdd3);
	if (ret)
		return ret;

unset_vdd3:
	ret = regulator_set_voltage(er->vdd3, 0, EUSB2_3P0_VOL_MAX);
	if (ret < 0)
		return ret;

put_vdd3_lpm:
	ret = regulator_set_load(er->vdd3, 0);
	if (ret < 0)
		return ret;

disable_vdd18:
	ret = regulator_disable(er->vdd18);
	if (ret)
		return ret;

unset_vdd18:
	ret = regulator_set_voltage(er->vdd18, 0, EUSB2_1P8_VOL_MAX);
	if (ret < 0)
		return ret;

put_vdd18_lpm:
	ret = regulator_set_load(er->vdd18, 0);
	if (ret < 0)
		return ret;

err_vdd18:
	/* case handling when regulator turning on failed */
	if (!er->power_enabled)
		return -EINVAL;

	er->power_enabled = false;
	dev_dbg(er->ur.dev, "eUSB2 repeater's regulators are turned OFF.\n");
	return ret;
}

#define INIT_MAX_CNT 5
static int eusb2_repeater_power(struct eusb2_repeater *er, bool on)
{
	int ret;

	if (er->power_error)
		return er->power_error;
	ret = eusb2_repeater_power_impl(er, on);
	if (ret) {
		er->power_error = ret;
		dev_err(er->ur.dev,
			"power transaction failed: %d; further power changes blocked\n", ret);
	}
	return ret;
}

static unsigned int diag_init;
module_param_named(diag_init, diag_init, uint, 0444);

static int eusb2_repeater_init_impl(struct usb_repeater *ur);
static int eusb2_repeater_init(struct usb_repeater *ur)
{
	int ret;

	WRITE_ONCE(diag_init, 10000 + EINPROGRESS);
	ret = eusb2_repeater_init_impl(ur);
	if (ret && ret != -EOPNOTSUPP && (ur->flags & BIT(0))) {
		struct eusb2_repeater *er = container_of(ur, struct eusb2_repeater, ur);
		int clear_enable, clear_value;

		clear_enable = eusb2_repeater_masked_write(er, EUSB2_FORCE_EN_5, F_CLK_19P2M_EN, 0);
		clear_value = eusb2_repeater_masked_write(er, EUSB2_FORCE_VAL_5, V_CLK_19P2M_EN, 0);
		if (clear_enable || clear_value)
			dev_err(ur->dev, "host clock cleanup indeterminate: %d/%d\n", clear_enable, clear_value);
	}
	WRITE_ONCE(diag_init, (READ_ONCE(diag_init) / 10000) * 10000 - ret);
	return ret;
}

static int eusb2_repeater_init_impl(struct usb_repeater *ur)
{
	struct eusb2_repeater *er = container_of(ur, struct eusb2_repeater, ur);
	unsigned int rptr_init_cnt = INIT_MAX_CNT;
	u8 status;
	int ret;

	bool host = ur->flags & BIT(0);

	/* The controller/PHY gates remain closed until VBUS and WCD are qualified. */
	if (host && (er->host_param_override_seq_cnt != ARRAY_SIZE(uke_host_tuning) ||
		     memcmp(er->host_param_override_seq, uke_host_tuning, sizeof(uke_host_tuning))))
		return -EOPNOTSUPP;
	WRITE_ONCE(diag_init, 2 * 10000 + EINPROGRESS);
	ret = eusb2_repeater_update_seq(er,
		host ? er->host_param_override_seq : er->param_override_seq,
		host ? er->host_param_override_seq_cnt : er->param_override_seq_cnt);
	if (ret)
		return ret;
	/* Shared rails retain host forcing; always reconcile it on device return. */
	WRITE_ONCE(diag_init, 3 * 10000 + EINPROGRESS);
	ret = eusb2_repeater_masked_write(er, EUSB2_FORCE_EN_5, F_CLK_19P2M_EN,
					host ? F_CLK_19P2M_EN : 0);
	if (ret)
		return ret;
	ret = eusb2_repeater_masked_write(er, EUSB2_FORCE_VAL_5, V_CLK_19P2M_EN,
					host ? V_CLK_19P2M_EN : 0);
	if (ret)
		return ret;
	WRITE_ONCE(diag_init, 4 * 10000 + EINPROGRESS);
	do {
		ret = eusb2_repeater_reg_read(er, &status, EUSB2_RPTR_STATUS, 1);
		if (ret)
			return ret;
		if (status & RPTR_OK)
			return 0;
		usleep_range(10, 20);
	} while (--rptr_init_cnt);
	return -ETIMEDOUT;
}

static int eusb2_repeater_reset(struct usb_repeater *ur,
				bool bring_out_of_reset)
{
	struct eusb2_repeater *er =
			container_of(ur, struct eusb2_repeater, ur);

	dev_dbg(ur->dev, "eUSB2 repeater %s\n",
		bring_out_of_reset ? "out of reset" : "hold into reset");
	return eusb2_repeater_masked_write(er, EUSB2_EN_CTL1, EUSB2_RPTR_EN,
		bring_out_of_reset ? EUSB2_RPTR_EN : 0x0);
}

static int eusb2_repeater_powerup(struct usb_repeater *ur)
{
	struct eusb2_repeater *er =
			container_of(ur, struct eusb2_repeater, ur);

	return eusb2_repeater_power(er, true);
}

static int eusb2_repeater_powerdown(struct usb_repeater *ur)
{
	struct eusb2_repeater *er =
			container_of(ur, struct eusb2_repeater, ur);

	return eusb2_repeater_power(er, false);
}


static int eusb2_repeater_read_overrides(struct device *dev, const char *prop,
		u32 **seq, u8 *seq_cnt)
{
	int num_elem, ret;

	num_elem = of_property_count_elems_of_size(dev->of_node, prop, sizeof(**seq));
	if (num_elem > 0) {
		if (num_elem > U8_MAX || num_elem % 2) {
			dev_err(dev, "invalid len for %s\n", prop);
			return -EINVAL;
		}

		*seq_cnt = num_elem;
		*seq = devm_kcalloc(dev, num_elem, sizeof(**seq), GFP_KERNEL);
		if (!*seq)
			return -ENOMEM;

		ret = of_property_read_u32_array(dev->of_node, prop, *seq, num_elem);
		if (ret) {
			dev_err(dev, "%s read failed %d\n", prop, ret);
			return ret;
		}
	}

	return 0;
}

static unsigned int diag_probe;
module_param_named(diag_probe, diag_probe, uint, 0444);

static int eusb2_repeater_probe_impl(struct platform_device *pdev);
static int eusb2_repeater_probe(struct platform_device *pdev)
{
	int ret;

	WRITE_ONCE(diag_probe, 10000 + EINPROGRESS);
	ret = eusb2_repeater_probe_impl(pdev);
	WRITE_ONCE(diag_probe, (READ_ONCE(diag_probe) / 10000) * 10000 - ret);
	return ret;
}

static int eusb2_repeater_probe_impl(struct platform_device *pdev)
{
	struct eusb2_repeater *er;
	struct device *dev = &pdev->dev;

	int ret = 0;
	u32 base;

	er = devm_kzalloc(dev, sizeof(*er), GFP_KERNEL);
	if (!er) {
		ret = -ENOMEM;
		goto err_probe;
	}

	WRITE_ONCE(diag_probe, 2 * 10000 + EINPROGRESS);
	er->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!er->regmap) {
		dev_err(&pdev->dev, "failed to get parent's regmap\n");
		ret = -EINVAL;
		goto err_probe;
	}

	ret = of_property_read_u32(pdev->dev.of_node, "reg", &base);
	if (ret < 0) {
		dev_err(&pdev->dev, "failed to get reg base address:%d\n", ret);
		goto err_probe;
	}

	er->reg_base = base;
	WRITE_ONCE(diag_probe, 3 * 10000 + EINPROGRESS);
	er->vdd3 = devm_regulator_get(dev, "vdd3");
	if (IS_ERR(er->vdd3)) {
		dev_err(dev, "unable to get vdd3 supply\n");
		ret = PTR_ERR(er->vdd3);
		goto err_probe;
	}

	WRITE_ONCE(diag_probe, 4 * 10000 + EINPROGRESS);
	er->vdd18 = devm_regulator_get(dev, "vdd18");
	if (IS_ERR(er->vdd18)) {
		dev_err(dev, "unable to get vdd18 supply\n");
		ret = PTR_ERR(er->vdd18);
		goto err_probe;
	}
	/*This is the device parameters.*/
	WRITE_ONCE(diag_probe, 5 * 10000 + EINPROGRESS);
	ret = eusb2_repeater_read_overrides(dev, "qcom,param-override-seq",
		&er->param_override_seq, &er->param_override_seq_cnt);
	if (ret < 0)
		goto err_probe;
	if (of_find_property(dev->of_node, "qcom,param-override-seq-host", NULL)) {
		ret = eusb2_repeater_read_overrides(dev, "qcom,param-override-seq-host",
			&er->host_param_override_seq, &er->host_param_override_seq_cnt);
		if (ret || er->host_param_override_seq_cnt != ARRAY_SIZE(uke_host_tuning) ||
		    memcmp(er->host_param_override_seq, uke_host_tuning, sizeof(uke_host_tuning))) {
			er->host_param_override_seq_cnt = 0;
			dev_warn(dev, "unqualified host tuning ignored; peripheral profile retained\n");
		}
	}

	er->ur.dev = dev;
	platform_set_drvdata(pdev, er);

	er->ur.init		= eusb2_repeater_init;
	er->ur.reset		= eusb2_repeater_reset;
	er->ur.powerup		= eusb2_repeater_powerup;
	er->ur.powerdown	= eusb2_repeater_powerdown;
	er->ur.get_version	= eusb2_repeater_get_version;

	WRITE_ONCE(diag_probe, 6 * 10000 + EINPROGRESS);
	ret = usb_add_repeater_dev(&er->ur);
	if (ret)
		goto err_probe;

	return 0;

err_probe:
	return ret;
}

static void eusb2_repeater_remove(struct platform_device *pdev)
{
	struct eusb2_repeater *er = platform_get_drvdata(pdev);

	if (!er)
		return;

	usb_remove_repeater_dev(&er->ur);
	eusb2_repeater_power(er, false);
}

static const struct of_device_id eusb2_repeater_id_table[] = {
	{
		.compatible = "qcom,pmic-eusb2-repeater",
	},
	{ },
};
MODULE_DEVICE_TABLE(of, eusb2_repeater_id_table);

static struct platform_driver eusb2_repeater_driver = {
	.probe		= eusb2_repeater_probe,
	.remove		= eusb2_repeater_remove,
	.driver = {
		.name	= "eusb2-repeater-uke",
		.suppress_bind_attrs = true,
		.of_match_table = of_match_ptr(eusb2_repeater_id_table),
	},
};

module_platform_driver(eusb2_repeater_driver);
MODULE_DESCRIPTION("QTI PMIC eUSB2 repeater driver");
MODULE_LICENSE("GPL");
