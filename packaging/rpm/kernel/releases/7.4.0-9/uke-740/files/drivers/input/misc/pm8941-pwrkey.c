// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2010-2011, 2020-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2014, Sony Mobile Communications Inc.
 */

#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/log2.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/regmap.h>
#include <linux/uke-o82-touch.h>
#include <linux/workqueue.h>

#define PON_REV2			0x01

#define PON_SUBTYPE			0x05

#define PON_SUBTYPE_PRIMARY		0x01
#define PON_SUBTYPE_SECONDARY		0x02
#define PON_SUBTYPE_1REG		0x03
#define PON_SUBTYPE_GEN2_PRIMARY	0x04
#define PON_SUBTYPE_GEN2_SECONDARY	0x05
#define PON_SUBTYPE_GEN3_PBS		0x08
#define PON_SUBTYPE_GEN3_HLOS		0x09

#define PON_RT_STS			0x10
#define  PON_KPDPWR_N_SET		BIT(0)
#define  PON_RESIN_N_SET		BIT(1)
#define  PON_GEN3_RESIN_N_SET		BIT(6)
#define  PON_GEN3_KPDPWR_N_SET		BIT(7)

#define PON_PS_HOLD_RST_CTL		0x5a
#define PON_PS_HOLD_RST_CTL2		0x5b
#define  PON_PS_HOLD_ENABLE		BIT(7)
#define  PON_PS_HOLD_TYPE_MASK		0x0f
#define  PON_PS_HOLD_TYPE_WARM_RESET	1
#define  PON_PS_HOLD_TYPE_SHUTDOWN	4
#define  PON_PS_HOLD_TYPE_HARD_RESET	7

#define PON_PULL_CTL			0x70
#define  PON_KPDPWR_PULL_UP		BIT(1)
#define  PON_RESIN_PULL_UP		BIT(0)

#define PON_DBC_CTL			0x71
#define  PON_DBC_DELAY_MASK_GEN1	0x7
#define  PON_DBC_DELAY_MASK_GEN2	0xf
#define  PON_DBC_SHIFT_GEN1		6
#define  PON_DBC_SHIFT_GEN2		14

struct pm8941_data {
	bool		bark;
	u8		bark_pin;
	unsigned int	pull_up_bit;
	unsigned int	status_bit;
	bool		supports_ps_hold_poff_config;
	bool		supports_debounce_config;
	bool		has_pon_pbs;
	bool		wakeup_source_default;
	const char	*name;
	const char	*phys;
};

struct pm8941_pwrkey {
	struct uke_bark *bark;
	bool uke_power;
	struct device *dev;
	int irq;
	u32 baseaddr;
	u32 pon_pbs_baseaddr;
	struct regmap *regmap;
	struct input_dev *input;

	unsigned int revision;
	unsigned int subtype;
	struct notifier_block reboot_notifier;

	u32 code;
	u32 sw_debounce_time_us;
	ktime_t sw_debounce_end_time;
	bool last_status;
	const struct pm8941_data *data;
};

/*
 * Uke PMK8550 pre-reset warnings. Xiaomi's pm8941-pwrkey driver
 * samples KPDPWR on both bark IRQs. O82 queues its second check
 * DISPLAY_DELAY_SHUTDOWN_TIME_MS later (mi_dsi_panel.h).
 * Notify O82 only after confirmation. Reset policy stays with PON.
 */
static BLOCKING_NOTIFIER_HEAD(uke_o82_warnings);
static bool uke_o82_held;

int uke_o82_bark_register(struct notifier_block *nb)
{
	return blocking_notifier_chain_register(&uke_o82_warnings, nb);
}
EXPORT_SYMBOL_GPL(uke_o82_bark_register);

void uke_o82_bark_unregister(struct notifier_block *nb)
{
	blocking_notifier_chain_unregister(&uke_o82_warnings, nb);
}
EXPORT_SYMBOL_GPL(uke_o82_bark_unregister);

#define UKE_BARK_DELAY_MS 1800

struct uke_bark {
	struct list_head node;
	struct pm8941_pwrkey *key;
	struct delayed_work work;
	unsigned long deadline;
	u64 edges, armed, cancelled, confirmed, errors;
	bool pending, latched, paused, held;
};

/* Both warning devices and the normal power key share the PON parent. */
static DEFINE_MUTEX(uke_bark_lock);
static LIST_HEAD(uke_barks);

/* Both lines describe the same power key. Release only the last owner. */
static void uke_bark_update(struct uke_bark *line, bool held)
{
	struct uke_bark *bark;
	bool any = false;

	lockdep_assert_held(&uke_bark_lock);
	if (line->held == held)
		return;

	line->held = held;
	list_for_each_entry(bark, &uke_barks, node)
		any |= bark->held;
	if (any != uke_o82_held) {
		uke_o82_held = any;
		blocking_notifier_call_chain(&uke_o82_warnings, any, NULL);
	}
}

static void uke_bark_cancel(struct uke_bark *bark)
{
	lockdep_assert_held(&uke_bark_lock);
	bark->latched = false;
	uke_bark_update(bark, false);
	if (!bark->pending)
		return;

	bark->pending = false;
	bark->cancelled++;
	cancel_delayed_work(&bark->work);
	sysfs_notify(&bark->key->dev->kobj, NULL, "uke_bark_status");
}

static void uke_bark_key_edge(struct pm8941_pwrkey *key)
{
	struct uke_bark *bark;

	mutex_lock(&uke_bark_lock);
	list_for_each_entry(bark, &uke_barks, node)
		if (bark->key->dev->parent == key->dev->parent)
			uke_bark_cancel(bark);
	mutex_unlock(&uke_bark_lock);
}

static bool uke_bark_pressed(struct uke_bark *bark)
{
	struct pm8941_pwrkey *key = bark->key;
	unsigned int status;

	if (regmap_read(key->regmap, key->baseaddr + PON_RT_STS, &status)) {
		bark->errors++;
		return false;
	}
	return status & PON_GEN3_KPDPWR_N_SET;
}

static void uke_bark_check(struct work_struct *work)
{
	struct uke_bark *bark = container_of(to_delayed_work(work), struct uke_bark, work);
	unsigned long now;

	mutex_lock(&uke_bark_lock);
	if (!bark->pending || bark->paused)
		goto out;
	/* A cancelled callback may have been waiting behind a newer IRQ. */
	now = jiffies;
	if (time_before(now, bark->deadline)) {
		mod_delayed_work(system_wq, &bark->work, bark->deadline - now);
		goto out;
	}
	if (!uke_bark_pressed(bark)) {
		uke_bark_cancel(bark);
		goto out;
	}
	bark->pending = false;
	bark->confirmed++;
	uke_bark_update(bark, true);
	sysfs_notify(&bark->key->dev->kobj, NULL, "uke_bark_status");
out:
	mutex_unlock(&uke_bark_lock);
}

static irqreturn_t uke_bark_irq(int irq, void *data)
{
	struct uke_bark *bark = data;
	unsigned long delay = msecs_to_jiffies(UKE_BARK_DELAY_MS);

	mutex_lock(&uke_bark_lock);
	if (bark->paused)
		goto out;
	bark->edges++;
	if (!uke_bark_pressed(bark)) {
		uke_bark_cancel(bark);
		goto out;
	}
	if (!bark->latched) {
		bark->latched = true;
		bark->pending = true;
		bark->armed++;
		bark->deadline = jiffies + delay;
		mod_delayed_work(system_wq, &bark->work, delay);
		sysfs_notify(&bark->key->dev->kobj, NULL, "uke_bark_status");
	}
out:
	mutex_unlock(&uke_bark_lock);
	return IRQ_HANDLED;
}

static ssize_t uke_bark_status_show(struct device *dev, struct device_attribute *attr,
				    char *buf)
{
	struct pm8941_pwrkey *key = dev_get_drvdata(dev);
	struct uke_bark *bark = key->bark;
	ssize_t len;

	mutex_lock(&uke_bark_lock);
	len = sysfs_emit(buf, "edges=%llu armed=%llu cancelled=%llu confirmed=%llu errors=%llu pending=%u paused=%u\n",
			 bark->edges, bark->armed, bark->cancelled, bark->confirmed,
			 bark->errors, bark->pending, bark->paused);
	mutex_unlock(&uke_bark_lock);
	return len;
}
static DEVICE_ATTR_ADMIN_RO(uke_bark_status);

static struct attribute *uke_bark_attrs[] = {
	&dev_attr_uke_bark_status.attr,
	NULL,
};
static const struct attribute_group uke_bark_group = { .attrs = uke_bark_attrs };

static void uke_bark_pause(struct uke_bark *bark)
{
	mutex_lock(&uke_bark_lock);
	bark->paused = true;
	uke_bark_cancel(bark);
	mutex_unlock(&uke_bark_lock);
	cancel_delayed_work_sync(&bark->work);
}

static void uke_bark_detach(void *data)
{
	struct uke_bark *bark = data;

	/* devres has already joined the threaded IRQ. */
	uke_bark_pause(bark);
	mutex_lock(&uke_bark_lock);
	list_del(&bark->node);
	mutex_unlock(&uke_bark_lock);
}

static int uke_bark_probe(struct platform_device *pdev, struct pm8941_pwrkey *key)
{
	struct device *dev = &pdev->dev;
	struct uke_bark *bark;
	int ret;

	bark = devm_kzalloc(dev, sizeof(*bark), GFP_KERNEL);
	if (!bark)
		return -ENOMEM;

	bark->key = key;
	key->bark = bark;
	INIT_DELAYED_WORK(&bark->work, uke_bark_check);
	platform_set_drvdata(pdev, key);
	ret = devm_device_add_group(dev, &uke_bark_group);
	if (ret)
		return ret;

	mutex_lock(&uke_bark_lock);
	list_add(&bark->node, &uke_barks);
	mutex_unlock(&uke_bark_lock);
	ret = devm_add_action_or_reset(dev, uke_bark_detach, bark);
	if (ret)
		return ret;
	return devm_request_threaded_irq(dev, key->irq, NULL, uke_bark_irq,
					 IRQF_ONESHOT, key->data->name, bark);
}

static bool uke_bark_route(struct pm8941_pwrkey *key)
{
	struct device_node *np = key->dev->of_node;
	u32 cells[4], code;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !of_device_is_compatible(key->dev->parent->of_node, "qcom,pm8998-pon") ||
	    key->baseaddr != 0x1300 ||
	    of_property_count_u32_elems(np, "interrupts") != ARRAY_SIZE(cells) ||
	    of_property_read_u32_array(np, "interrupts", cells, ARRAY_SIZE(cells)) ||
	    of_property_read_u32(np, "linux,code", &code))
		return false;

	return !cells[0] && cells[1] == 0x13 && cells[2] == key->data->bark_pin &&
	       cells[3] == IRQ_TYPE_EDGE_BOTH && code == KEY_POWER;
}

static int pm8941_reboot_notify(struct notifier_block *nb,
				unsigned long code, void *unused)
{
	struct pm8941_pwrkey *pwrkey = container_of(nb, struct pm8941_pwrkey,
						    reboot_notifier);
	unsigned int enable_reg;
	unsigned int reset_type;
	int error;

	/* PMICs with revision 0 have the enable bit in same register as ctrl */
	if (pwrkey->revision == 0)
		enable_reg = PON_PS_HOLD_RST_CTL;
	else
		enable_reg = PON_PS_HOLD_RST_CTL2;

	error = regmap_update_bits(pwrkey->regmap,
				   pwrkey->baseaddr + enable_reg,
				   PON_PS_HOLD_ENABLE,
				   0);
	if (error)
		dev_err(pwrkey->dev,
			"unable to clear ps hold reset enable: %d\n",
			error);

	/*
	 * Updates of PON_PS_HOLD_ENABLE requires 3 sleep cycles between
	 * writes.
	 */
	usleep_range(100, 1000);

	switch (code) {
	case SYS_HALT:
	case SYS_POWER_OFF:
		reset_type = PON_PS_HOLD_TYPE_SHUTDOWN;
		break;
	case SYS_RESTART:
	default:
		if (reboot_mode == REBOOT_WARM)
			reset_type = PON_PS_HOLD_TYPE_WARM_RESET;
		else
			reset_type = PON_PS_HOLD_TYPE_HARD_RESET;
		break;
	}

	error = regmap_update_bits(pwrkey->regmap,
				   pwrkey->baseaddr + PON_PS_HOLD_RST_CTL,
				   PON_PS_HOLD_TYPE_MASK,
				   reset_type);
	if (error)
		dev_err(pwrkey->dev, "unable to set ps hold reset type: %d\n",
			error);

	error = regmap_update_bits(pwrkey->regmap,
				   pwrkey->baseaddr + enable_reg,
				   PON_PS_HOLD_ENABLE,
				   PON_PS_HOLD_ENABLE);
	if (error)
		dev_err(pwrkey->dev, "unable to re-set enable: %d\n", error);

	return NOTIFY_DONE;
}

static irqreturn_t pm8941_pwrkey_irq(int irq, void *_data)
{
	struct pm8941_pwrkey *pwrkey = _data;
	unsigned int sts;
	int err;

	if (pwrkey->uke_power)
		uke_bark_key_edge(pwrkey);

	if (pwrkey->sw_debounce_time_us) {
		if (ktime_before(ktime_get(), pwrkey->sw_debounce_end_time)) {
			dev_dbg(pwrkey->dev,
				"ignoring key event received before debounce end %lld us\n",
				ktime_to_us(pwrkey->sw_debounce_end_time));
			return IRQ_HANDLED;
		}
	}

	err = regmap_read(pwrkey->regmap, pwrkey->baseaddr + PON_RT_STS, &sts);
	if (err)
		return IRQ_HANDLED;

	sts &= pwrkey->data->status_bit;

	if (pwrkey->sw_debounce_time_us && !sts)
		pwrkey->sw_debounce_end_time = ktime_add_us(ktime_get(),
						pwrkey->sw_debounce_time_us);

	/*
	 * Simulate a press event in case a release event occurred without a
	 * corresponding press event.
	 */
	if (!pwrkey->last_status && !sts) {
		input_report_key(pwrkey->input, pwrkey->code, 1);
		input_sync(pwrkey->input);
	}
	pwrkey->last_status = sts;

	input_report_key(pwrkey->input, pwrkey->code, sts);
	input_sync(pwrkey->input);

	return IRQ_HANDLED;
}

static int pm8941_pwrkey_sw_debounce_init(struct pm8941_pwrkey *pwrkey)
{
	unsigned int val, addr, mask;
	int error;

	if (pwrkey->data->has_pon_pbs && !pwrkey->pon_pbs_baseaddr) {
		dev_err(pwrkey->dev,
			"PON_PBS address missing, can't read HW debounce time\n");
		return 0;
	}

	if (pwrkey->pon_pbs_baseaddr)
		addr = pwrkey->pon_pbs_baseaddr + PON_DBC_CTL;
	else
		addr = pwrkey->baseaddr + PON_DBC_CTL;
	error = regmap_read(pwrkey->regmap, addr, &val);
	if (error)
		return error;

	if (pwrkey->subtype >= PON_SUBTYPE_GEN2_PRIMARY)
		mask = 0xf;
	else
		mask = 0x7;

	pwrkey->sw_debounce_time_us =
		2 * USEC_PER_SEC / (1 << (mask - (val & mask)));

	dev_dbg(pwrkey->dev, "SW debounce time = %u us\n",
		pwrkey->sw_debounce_time_us);

	return 0;
}

static int pm8941_pwrkey_suspend(struct device *dev)
{
	struct pm8941_pwrkey *pwrkey = dev_get_drvdata(dev);

	if (pwrkey->bark) {
		uke_bark_pause(pwrkey->bark);
		return 0;
	}
	if (device_may_wakeup(dev))
		enable_irq_wake(pwrkey->irq);

	return 0;
}

static int pm8941_pwrkey_resume(struct device *dev)
{
	struct pm8941_pwrkey *pwrkey = dev_get_drvdata(dev);

	if (pwrkey->bark) {
		mutex_lock(&uke_bark_lock);
		pwrkey->bark->paused = false;
		mutex_unlock(&uke_bark_lock);
		return 0;
	}
	if (device_may_wakeup(dev))
		disable_irq_wake(pwrkey->irq);

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(pm8941_pwr_key_pm_ops,
				pm8941_pwrkey_suspend, pm8941_pwrkey_resume);

static int pm8941_pwrkey_probe(struct platform_device *pdev)
{
	struct pm8941_pwrkey *pwrkey;
	bool pull_up, wakeup;
	struct device *parent;
	struct device_node *regmap_node;
	const __be32 *addr;
	u32 req_delay, mask, delay_shift;
	int error;

	if (of_property_read_u32(pdev->dev.of_node, "debounce", &req_delay))
		req_delay = 15625;

	if (req_delay > 2000000 || req_delay == 0) {
		dev_err(&pdev->dev, "invalid debounce time: %u\n", req_delay);
		return -EINVAL;
	}

	pull_up = of_property_read_bool(pdev->dev.of_node, "bias-pull-up");

	pwrkey = devm_kzalloc_obj(&pdev->dev, *pwrkey);
	if (!pwrkey)
		return -ENOMEM;

	pwrkey->dev = &pdev->dev;
	pwrkey->data = of_device_get_match_data(&pdev->dev);

	parent = pdev->dev.parent;
	regmap_node = pdev->dev.of_node;
	pwrkey->regmap = dev_get_regmap(parent, NULL);
	if (!pwrkey->regmap) {
		regmap_node = parent->of_node;
		/*
		 * We failed to get regmap for parent. Let's see if we are
		 * a child of pon node and read regmap and reg from its
		 * parent.
		 */
		pwrkey->regmap = dev_get_regmap(parent->parent, NULL);
		if (!pwrkey->regmap) {
			dev_err(&pdev->dev, "failed to locate regmap\n");
			return -ENODEV;
		}
	}

	addr = of_get_address(regmap_node, 0, NULL, NULL);
	if (!addr) {
		dev_err(&pdev->dev, "reg property missing\n");
		return -EINVAL;
	}
	pwrkey->baseaddr = be32_to_cpup(addr);

	if (pwrkey->data->has_pon_pbs) {
		/* PON_PBS base address is optional */
		addr = of_get_address(regmap_node, 1, NULL, NULL);
		if (addr)
			pwrkey->pon_pbs_baseaddr = be32_to_cpup(addr);
	}

	if (pwrkey->data->bark && !uke_bark_route(pwrkey))
		return -ENODEV;

	pwrkey->irq = platform_get_irq(pdev, 0);
	if (pwrkey->irq < 0)
		return pwrkey->irq;

	error = regmap_read(pwrkey->regmap, pwrkey->baseaddr + PON_REV2,
			    &pwrkey->revision);
	if (error) {
		dev_err(&pdev->dev, "failed to read revision: %d\n", error);
		return error;
	}

	error = regmap_read(pwrkey->regmap, pwrkey->baseaddr + PON_SUBTYPE,
			    &pwrkey->subtype);
	if (error) {
		dev_err(&pdev->dev, "failed to read subtype: %d\n", error);
		return error;
	}

	if (pwrkey->data->bark) {
		if (pwrkey->subtype != PON_SUBTYPE_GEN3_HLOS)
			return -ENODEV;
		return uke_bark_probe(pdev, pwrkey);
	}
	pwrkey->uke_power = pwrkey->data->status_bit == PON_GEN3_KPDPWR_N_SET &&
			    of_machine_is_compatible("xiaomi,uke");

	error = of_property_read_u32(pdev->dev.of_node, "linux,code",
				     &pwrkey->code);
	if (error) {
		dev_dbg(&pdev->dev,
			"no linux,code assuming power (%d)\n", error);
		pwrkey->code = KEY_POWER;
	}

	pwrkey->input = devm_input_allocate_device(&pdev->dev);
	if (!pwrkey->input) {
		dev_dbg(&pdev->dev, "unable to allocate input device\n");
		return -ENOMEM;
	}

	input_set_capability(pwrkey->input, EV_KEY, pwrkey->code);

	pwrkey->input->name = pwrkey->data->name;
	pwrkey->input->phys = pwrkey->data->phys;

	if (pwrkey->data->supports_debounce_config) {
		if (pwrkey->subtype >= PON_SUBTYPE_GEN2_PRIMARY) {
			mask = PON_DBC_DELAY_MASK_GEN2;
			delay_shift = PON_DBC_SHIFT_GEN2;
		} else {
			mask = PON_DBC_DELAY_MASK_GEN1;
			delay_shift = PON_DBC_SHIFT_GEN1;
		}

		req_delay = (req_delay << delay_shift) / USEC_PER_SEC;
		req_delay = ilog2(req_delay);

		error = regmap_update_bits(pwrkey->regmap,
					   pwrkey->baseaddr + PON_DBC_CTL,
					   mask,
					   req_delay);
		if (error) {
			dev_err(&pdev->dev, "failed to set debounce: %d\n",
				error);
			return error;
		}
	}

	error = pm8941_pwrkey_sw_debounce_init(pwrkey);
	if (error)
		return error;

	if (pwrkey->data->pull_up_bit) {
		error = regmap_update_bits(pwrkey->regmap,
					   pwrkey->baseaddr + PON_PULL_CTL,
					   pwrkey->data->pull_up_bit,
					   pull_up ? pwrkey->data->pull_up_bit :
						     0);
		if (error) {
			dev_err(&pdev->dev, "failed to set pull: %d\n", error);
			return error;
		}
	}

	error = devm_request_threaded_irq(&pdev->dev, pwrkey->irq,
					  NULL, pm8941_pwrkey_irq,
					  IRQF_ONESHOT,
					  pwrkey->data->name, pwrkey);
	if (error) {
		dev_err(&pdev->dev, "failed requesting IRQ: %d\n", error);
		return error;
	}

	error = input_register_device(pwrkey->input);
	if (error) {
		dev_err(&pdev->dev, "failed to register input device: %d\n",
			error);
		return error;
	}

	if (pwrkey->data->supports_ps_hold_poff_config) {
		pwrkey->reboot_notifier.notifier_call = pm8941_reboot_notify;
		error = register_reboot_notifier(&pwrkey->reboot_notifier);
		if (error) {
			dev_err(&pdev->dev, "failed to register reboot notifier: %d\n",
				error);
			return error;
		}
	}

	wakeup = pwrkey->data->wakeup_source_default ||
		of_property_read_bool(pdev->dev.of_node, "wakeup-source");

	platform_set_drvdata(pdev, pwrkey);
	device_init_wakeup(&pdev->dev, wakeup);

	return 0;
}

static void pm8941_pwrkey_remove(struct platform_device *pdev)
{
	struct pm8941_pwrkey *pwrkey = platform_get_drvdata(pdev);

	if (pwrkey->data->supports_ps_hold_poff_config)
		unregister_reboot_notifier(&pwrkey->reboot_notifier);
}

static const struct pm8941_data pwrkey_data = {
	.pull_up_bit = PON_KPDPWR_PULL_UP,
	.status_bit = PON_KPDPWR_N_SET,
	.name = "pm8941_pwrkey",
	.phys = "pm8941_pwrkey/input0",
	.supports_ps_hold_poff_config = true,
	.supports_debounce_config = true,
	.has_pon_pbs = false,
	.wakeup_source_default = true,
};

static const struct pm8941_data resin_data = {
	.pull_up_bit = PON_RESIN_PULL_UP,
	.status_bit = PON_RESIN_N_SET,
	.name = "pm8941_resin",
	.phys = "pm8941_resin/input0",
	.supports_ps_hold_poff_config = true,
	.supports_debounce_config = true,
	.has_pon_pbs = false,
	.wakeup_source_default = false,
};

static const struct pm8941_data pon_gen3_pwrkey_data = {
	.status_bit = PON_GEN3_KPDPWR_N_SET,
	.name = "pmic_pwrkey",
	.phys = "pmic_pwrkey/input0",
	.supports_ps_hold_poff_config = false,
	.supports_debounce_config = false,
	.has_pon_pbs = true,
	.wakeup_source_default = true,
};

static const struct pm8941_data pon_gen3_resin_data = {
	.status_bit = PON_GEN3_RESIN_N_SET,
	.name = "pmic_resin",
	.phys = "pmic_resin/input0",
	.supports_ps_hold_poff_config = false,
	.supports_debounce_config = false,
	.has_pon_pbs = true,
	.wakeup_source_default = false,
};

static const struct pm8941_data uke_power_bark = {
	.name = "pmic_pwrkey_bark",
	.bark = true,
	.bark_pin = 0,
};

static const struct pm8941_data uke_combo_bark = {
	.name = "pmic_pwrkey_resin_bark",
	.bark = true,
	.bark_pin = 2,
};

static const struct of_device_id pm8941_pwr_key_id_table[] = {
	{ .compatible = "qcom,pmk8350-pwrkey-bark", .data = &uke_power_bark },
	{ .compatible = "qcom,pmk8350-pwrkey-resin-bark", .data = &uke_combo_bark },
	{ .compatible = "qcom,pm8941-pwrkey", .data = &pwrkey_data },
	{ .compatible = "qcom,pm8941-resin", .data = &resin_data },
	{ .compatible = "qcom,pmk8350-pwrkey", .data = &pon_gen3_pwrkey_data },
	{ .compatible = "qcom,pmk8350-resin", .data = &pon_gen3_resin_data },
	{ }
};
MODULE_DEVICE_TABLE(of, pm8941_pwr_key_id_table);

static void pm8941_pwrkey_shutdown(struct platform_device *pdev)
{
	struct pm8941_pwrkey *key = platform_get_drvdata(pdev);

	if (key->bark)
		uke_bark_pause(key->bark);
}

static struct platform_driver pm8941_pwrkey_driver = {
	.shutdown = pm8941_pwrkey_shutdown,
	.probe = pm8941_pwrkey_probe,
	.remove = pm8941_pwrkey_remove,
	.driver = {
		.name = "pm8941-pwrkey",
		.pm = pm_sleep_ptr(&pm8941_pwr_key_pm_ops),
		.of_match_table = of_match_ptr(pm8941_pwr_key_id_table),
	},
};
module_platform_driver(pm8941_pwrkey_driver);

MODULE_DESCRIPTION("PM8941 Power Key driver");
MODULE_LICENSE("GPL v2");
