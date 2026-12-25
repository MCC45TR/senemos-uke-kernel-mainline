// SPDX-License-Identifier: GPL-2.0-only
/* Paired SMP2P events, with an optional physical initial-level sample. */
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/pm_wakeup.h>
#include <linux/property.h>
#include <linux/slab.h>
#include <linux/timekeeping.h>

#define SMP2P_SWITCH_INITIAL_RETRIES 120
#define SMP2P_SWITCH_INITIAL_DELAY_MS 250

struct smp2p_switch {
	struct device *dev;
	struct input_dev *input;
	struct mutex lock;
	struct delayed_work initial_work;
	unsigned int initial_retries;
	unsigned int code;
	int open_irq;
	int closed_irq;
	u64 changed_ns;
	u64 events;
	u64 misses;
	bool state;
	bool valid;
	bool suspended;
	bool remote_retry;
};

static int smp2p_switch_read_pair(struct smp2p_switch *sw)
{
	bool open, closed;
	int ret;

	ret = irq_get_irqchip_state(sw->open_irq, IRQCHIP_STATE_LINE_LEVEL, &open);
	if (ret)
		return ret;
	ret = irq_get_irqchip_state(sw->closed_irq, IRQCHIP_STATE_LINE_LEVEL, &closed);
	if (ret)
		return ret;
	/* Zero is not an initial-state report; both asserted is inconsistent. */
	if (open == closed)
		return -EAGAIN;
	return closed;
}

static int smp2p_switch_read(struct smp2p_switch *sw)
{
	int state = smp2p_switch_read_pair(sw);

	/*
	 * The two IRQ levels come from separate reads of one SMEM word.
	 * A transition in between can yield 00 or 11 and consume the only
	 * rising edge. Retry once without waiting or resampling the GPIO.
	 */
	return state == -EAGAIN ? smp2p_switch_read_pair(sw) : state;
}

/* Firmware may leave its paired event entry at 00 until the cover moves.
 * Borrow the board-declared physical input only for this initial sample;
 * retain its direction and release it before reporting. IRQs stay remote.
 */
static int smp2p_switch_read_initial(struct smp2p_switch *sw)
{
	struct gpio_desc *gpio;
	int state, next, ret;

	state = smp2p_switch_read(sw);
	if (state >= 0 || !IS_ENABLED(CONFIG_GPIOLIB) ||
	    !device_property_present(sw->dev, "state-gpios"))
		return state;
	gpio = gpiod_get(sw->dev, "state", GPIOD_ASIS);
	if (IS_ERR(gpio))
		return PTR_ERR(gpio);
	if (!gpio)
		return -ENODEV;
	ret = gpiod_get_direction(gpio);
	if (ret != 1) {
		if (!ret)
			ret = -EINVAL;
		goto put;
	}
	state = gpiod_get_value_cansleep(gpio);
	if (state < 0) {
		ret = state;
		goto put;
	}
	usleep_range(1000, 2000);
	next = gpiod_get_value_cansleep(gpio);
	if (next < 0)
		ret = next;
	else if (state > 1 || next > 1)
		ret = -EIO;
	else
		ret = state == next ? state : -EAGAIN;
put:
	gpiod_put(gpio);
	/* A remote state published during debounce takes precedence. */
	state = smp2p_switch_read(sw);
	if (state >= 0)
		return state;
	return ret;
}

/* All samples and queued retries are serialized with the two IRQ handlers. */
static int smp2p_switch_report(struct smp2p_switch *sw, int irq, bool initial)
{
	int state = initial ? smp2p_switch_read_initial(sw) : smp2p_switch_read(sw);

	sw->valid = state >= 0;
	if (!sw->valid) {
		sw->misses++;
		return state;
	}

	if (!sw->changed_ns || sw->state != state)
		sw->changed_ns = ktime_get_boottime_ns();
	sw->state = state;
	sw->initial_retries = 0;
	if (irq == sw->open_irq && !state && device_may_wakeup(sw->dev))
		pm_wakeup_event(sw->dev, 500);
	input_report_switch(sw->input, sw->code, state);
	input_sync(sw->input);
	return state;
}

static irqreturn_t smp2p_switch_irq(int irq, void *data)
{
	struct smp2p_switch *sw = data;

	mutex_lock(&sw->lock);
	sw->events++;
	if (smp2p_switch_report(sw, irq, false) >= 0) {
		/* A queued startup read must not overwrite the remote event. */
		sw->remote_retry = false;
		cancel_delayed_work(&sw->initial_work);
	} else if (!sw->suspended && !sw->remote_retry &&
		   ((sw->changed_ns && !sw->initial_retries) ||
		    sw->initial_retries >= SMP2P_SWITCH_INITIAL_RETRIES)) {
		/* Retry a torn edge once even after startup has timed out. */
		sw->remote_retry = true;
		queue_delayed_work(system_freezable_wq, &sw->initial_work,
				   msecs_to_jiffies(SMP2P_SWITCH_INITIAL_DELAY_MS));
	}
	mutex_unlock(&sw->lock);
	return IRQ_HANDLED;
}

static void smp2p_switch_initial_state(struct work_struct *work)
{
	struct smp2p_switch *sw = container_of(to_delayed_work(work),
					     struct smp2p_switch, initial_work);

	mutex_lock(&sw->lock);
	if (sw->suspended || sw->valid)
		goto out;
	if (sw->remote_retry) {
		sw->remote_retry = false;
		smp2p_switch_report(sw, 0, false);
		goto out;
	}
	/* A late provider/SMEM entry need not replay an already asserted edge. */
	if (smp2p_switch_report(sw, 0, true) >= 0)
		goto out;
	if (++sw->initial_retries < SMP2P_SWITCH_INITIAL_RETRIES)
		queue_delayed_work(system_freezable_wq, &sw->initial_work,
				   msecs_to_jiffies(SMP2P_SWITCH_INITIAL_DELAY_MS));
	else
		dev_warn(sw->dev, "Initial switch state unavailable; waiting for an event\n");
out:
	mutex_unlock(&sw->lock);
}

static void smp2p_switch_start(struct smp2p_switch *sw)
{
	mutex_lock(&sw->lock);
	sw->suspended = false;
	sw->valid = false;
	sw->remote_retry = false;
	sw->initial_retries = 0;
	mutex_unlock(&sw->lock);
	smp2p_switch_initial_state(&sw->initial_work.work);
}

static void smp2p_switch_work_cleanup(void *data)
{
	struct smp2p_switch *sw = data;

	cancel_delayed_work_sync(&sw->initial_work);
}

static void smp2p_switch_wake_cleanup(void *data)
{
	device_init_wakeup(data, false);
}

static int smp2p_switch_suspend(struct device *dev)
{
	struct smp2p_switch *sw = dev_get_drvdata(dev);

	mutex_lock(&sw->lock);
	sw->suspended = true;
	mutex_unlock(&sw->lock);
	cancel_delayed_work_sync(&sw->initial_work);
	return 0;
}

static int smp2p_switch_resume(struct device *dev)
{
	smp2p_switch_start(dev_get_drvdata(dev));
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(smp2p_switch_pm_ops, smp2p_switch_suspend, smp2p_switch_resume);

/* An input bit alone cannot distinguish an open switch from no sample. */
static ssize_t paired_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct smp2p_switch *sw = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&sw->lock);
	if (!sw->valid || sw->suspended)
		ret = -ENODATA;
	else
		ret = sysfs_emit(buf, "1 %u %u %llu %llu %llu\n", sw->code, sw->state,
				 sw->changed_ns, sw->events, sw->misses);
	mutex_unlock(&sw->lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(paired_state);

static struct attribute *smp2p_switch_attrs[] = {
	&dev_attr_paired_state.attr,
	NULL,
};
ATTRIBUTE_GROUPS(smp2p_switch);

static int smp2p_switch_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct smp2p_switch *sw;
	const char *label;
	int ret;

	sw = devm_kzalloc(dev, sizeof(*sw), GFP_KERNEL);
	if (!sw)
		return -ENOMEM;
	sw->dev = dev;
	mutex_init(&sw->lock);
	INIT_DELAYED_WORK(&sw->initial_work, smp2p_switch_initial_state);
	ret = device_property_read_u32(dev, "linux,code", &sw->code);
	if (ret || sw->code > SW_MAX)
		return dev_err_probe(dev, -EINVAL, "Invalid switch code\n");
	if (device_property_present(dev, "wakeup-source") && sw->code != SW_LID)
		return dev_err_probe(dev, -EINVAL, "Only lid-open wake is supported\n");
	sw->open_irq = platform_get_irq_byname(pdev, "open");
	if (sw->open_irq < 0)
		return sw->open_irq;
	sw->closed_irq = platform_get_irq_byname(pdev, "closed");
	if (sw->closed_irq < 0)
		return sw->closed_irq;
	if (sw->open_irq == sw->closed_irq)
		return -EINVAL;
	sw->input = devm_input_allocate_device(dev);
	if (!sw->input)
		return -ENOMEM;
	if (device_property_read_string(dev, "label", &label))
		label = dev_name(dev);
	sw->input->name = label;
	sw->input->id.bustype = BUS_HOST;
	input_set_capability(sw->input, EV_SW, sw->code);
	ret = input_register_device(sw->input);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, sw);
	if (device_property_present(dev, "wakeup-source")) {
		ret = device_init_wakeup(dev, true);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(dev, smp2p_switch_wake_cleanup, dev);
		if (ret)
			return ret;
	}
	/* IRQs release before work, and work releases before the input device. */
	ret = devm_add_action_or_reset(dev, smp2p_switch_work_cleanup, sw);
	if (ret)
		return ret;
	ret = devm_request_threaded_irq(dev, sw->open_irq, NULL, smp2p_switch_irq,
			IRQF_ONESHOT | IRQF_TRIGGER_RISING |
			(device_property_present(dev, "wakeup-source") ? IRQF_NO_SUSPEND : 0),
			label, sw);
	if (ret)
		return dev_err_probe(dev, ret, "Cannot request open event\n");
	ret = devm_request_threaded_irq(dev, sw->closed_irq, NULL, smp2p_switch_irq,
			IRQF_ONESHOT | IRQF_TRIGGER_RISING, label, sw);
	if (ret)
		return dev_err_probe(dev, ret, "Cannot request closed event\n");
	smp2p_switch_initial_state(&sw->initial_work.work);
	return 0;
}

static const struct of_device_id smp2p_switch_of_match[] = {
	{ .compatible = "qcom,smp2p-switch" },
	{ }
};
MODULE_DEVICE_TABLE(of, smp2p_switch_of_match);

static struct platform_driver smp2p_switch_driver = {
	.probe = smp2p_switch_probe,
	.driver = {
		.name = "qcom-smp2p-switch",
		.of_match_table = smp2p_switch_of_match,
		.dev_groups = smp2p_switch_groups,
		.pm = pm_sleep_ptr(&smp2p_switch_pm_ops),
	},
};
module_platform_driver(smp2p_switch_driver);
MODULE_DESCRIPTION("Qualcomm SMP2P paired switch input");
MODULE_LICENSE("GPL");
