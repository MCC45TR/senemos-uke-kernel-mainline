// SPDX-License-Identifier: GPL-2.0-only
/*
 * Backlight driver for the Kinetic KTZ8866
 *
 * Copyright (C) 2022, 2023 Jianhua Lu <lujianhua000@gmail.com>
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/ktz8866-uke.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/sysfs.h>
#include <linux/timekeeping.h>

#include "ktz8866-uke-levels.h"

/* Uke has one paired panel. The SSC callback cannot sleep or read I2C.
 * Publish the last successful code transition in one atomic snapshot.
 */
static atomic64_t uke_light_state = ATOMIC64_INIT(0);

u64 ktz8866_uke_light_state(void)
{
	return atomic64_read(&uke_light_state);
}
EXPORT_SYMBOL_GPL(ktz8866_uke_light_state);

static void ktz8866_uke_note_light(unsigned int code)
{
	if ((ktz8866_uke_light_state() & 0xffff) != code)
		atomic64_set(&uke_light_state,
			     ((u64)ktime_to_ms(ktime_get_boottime()) << 16) | code);
}

#define DEFAULT_BRIGHTNESS 1500
#define MAX_BRIGHTNESS 2047
#define REG_MAX 0x15

/* reg */
#define DEVICE_ID 0x01
#define BL_CFG1 0x02
#define BL_CFG2 0x03
#define BL_BRT_LSB 0x04
#define BL_BRT_MSB 0x05
#define BL_EN 0x08
#define LCD_BIAS_CFG1 0x09
#define LCD_BIAS_CFG2 0x0A
#define LCD_BIAS_CFG3 0x0B
#define LCD_BOOST_CFG 0x0C
#define OUTP_CFG 0x0D
#define OUTN_CFG 0x0E
#define FLAG 0x0F
#define BL_OPTION1 0x10
#define BL_OPTION2 0x11
#define PWM2DIG_LSBs 0x12
#define PWM2DIG_MSBs 0x13
#define BL_DIMMING 0x14
#define PWM_RAMP_TIME 0x15

/* definition */
#define BL_EN_BIT BIT(6)
#define LCD_BIAS_EN 0x9F
#define PWM_HYST 0x5
#define BL_CFG1_PWM_ENABLE BIT(0)
#define BL_CFG1_PWM_CONFIG BIT(2)
#define BL_CFG1_BLED_MAP BIT(3)
#define BL_CFG1_MODE_MASK (BL_CFG1_PWM_ENABLE | BL_CFG1_PWM_CONFIG | BL_CFG1_BLED_MAP)

struct ktz8866 {
	struct i2c_client *client;
	struct regmap *regmap;
	bool led_on;
	struct gpio_desc *enable_gpio;
	struct ktz8866 *peer;
	struct backlight_device *backlight;
	struct mutex lock;
	bool uke;
	bool secondary;
	unsigned int wake_ms, sleep_ms;
	bool wake_linear;
	unsigned int wakes, sleeps, fade_errors;
	unsigned int last_wake_ms, last_sleep_ms;
};

static const struct regmap_config ktz8866_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = REG_MAX,
};

static int ktz8866_write(struct ktz8866 *ktz, unsigned int reg,
			 unsigned int val)
{
	return regmap_write(ktz->regmap, reg, val);
}

static int ktz8866_update_bits(struct ktz8866 *ktz, unsigned int reg,
			       unsigned int mask, unsigned int val)
{
	return regmap_update_bits(ktz->regmap, reg, mask, val);
}

/*
 * Observe the firmware-adopted pair through its bound regmaps. The primary
 * lock also serializes the paired brightness writer. No mode, bias, GPIO or
 * brightness write is needed to read BL_CFG1 (KTZ8866-04b, Table 7).
 */
static ssize_t uke_dimming_state_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);
	unsigned int primary_cfg, secondary_cfg, mismatch;
	int primary_error, secondary_error;

	if (!ktz || !ktz->uke || ktz->secondary || !ktz->peer || !ktz->backlight)
		return -ENODEV;

	mutex_lock(&ktz->lock);
	primary_error = regmap_read(ktz->regmap, BL_CFG1, &primary_cfg);
	secondary_error = regmap_read(ktz->peer->regmap, BL_CFG1, &secondary_cfg);
	mutex_unlock(&ktz->lock);

	/* Never decode a failed read or silently publish only one chip's mode. */
	if (primary_error || secondary_error)
		return sysfs_emit(buf,
			"status=read-error primary_errno=%d secondary_errno=%d\n",
			primary_error, secondary_error);
	mismatch = (primary_cfg ^ secondary_cfg) & BL_CFG1_MODE_MASK;
	if (mismatch)
		return sysfs_emit(buf,
			"status=mismatch primary_cfg1=0x%02x secondary_cfg1=0x%02x mismatch_mask=0x%02x\n",
			primary_cfg, secondary_cfg,
			mismatch);

	return sysfs_emit(buf,
		"status=ok primary_cfg1=0x%02x secondary_cfg1=0x%02x mode=%s mapping=%s pwm_polarity=%s\n",
		primary_cfg, secondary_cfg,
		primary_cfg & BL_CFG1_PWM_ENABLE ? "i2c-times-pwm" : "i2c",
		primary_cfg & BL_CFG1_BLED_MAP ? "linear" : "exponential",
		primary_cfg & BL_CFG1_PWM_CONFIG ? "active-low" : "active-high");
}
static DEVICE_ATTR_RO(uke_dimming_state);

/* KTZ8866-04b pp. 21, 27 and 32. RAMP_SHAPE is independent of BLED_MAP. */
#define KTZ8866_RAMP_LINEAR BIT(1)

static ssize_t uke_fade_ms_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);
	unsigned int wake, sleep;

	mutex_lock(&ktz->lock);
	wake = ktz->wake_ms;
	sleep = ktz->sleep_ms;
	mutex_unlock(&ktz->lock);
	return sysfs_emit(buf, "%u %u\n", wake, sleep);
}

static ssize_t uke_fade_ms_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);
	unsigned int wake, sleep;
	char input[9], *tail, *first;

	if (!count || count >= sizeof(input) || memchr(buf, '\0', count))
		return -EINVAL;
	memcpy(input, buf, count);
	input[count] = '\0';
	tail = input;
	first = strsep(&tail, " ");
	if (!tail || kstrtouint(first, 10, &wake) || kstrtouint(tail, 10, &sleep) ||
	    !is_power_of_2(wake) || !is_power_of_2(sleep) ||
	    wake > 256 || sleep > 256)
		return -EINVAL;

	mutex_lock(&ktz->lock);
	ktz->wake_ms = wake;
	ktz->sleep_ms = sleep;
	mutex_unlock(&ktz->lock);
	return count;
}
static DEVICE_ATTR_RW(uke_fade_ms);

static ssize_t uke_wake_curve_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", READ_ONCE(ktz->wake_linear) ?
			  "linear" : "exponential");
}

static ssize_t uke_wake_curve_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);
	bool linear;

	if (memchr(buf, '\0', count))
		return -EINVAL;
	if (sysfs_streq(buf, "linear"))
		linear = true;
	else if (sysfs_streq(buf, "exponential"))
		linear = false;
	else
		return -EINVAL;

	mutex_lock(&ktz->lock);
	WRITE_ONCE(ktz->wake_linear, linear);
	mutex_unlock(&ktz->lock);
	return count;
}
static DEVICE_ATTR_RW(uke_wake_curve);

static ssize_t uke_fade_state_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct ktz8866 *ktz = dev_get_drvdata(dev);
	ssize_t len;

	mutex_lock(&ktz->lock);
	len = sysfs_emit(buf,
			 "wake=%u sleep=%u errors=%u last_wake_ms=%u last_sleep_ms=%u\n",
			 ktz->wakes, ktz->sleeps, ktz->fade_errors,
			 ktz->last_wake_ms, ktz->last_sleep_ms);
	mutex_unlock(&ktz->lock);
	return len;
}
static DEVICE_ATTR_RO(uke_fade_state);

static struct attribute *ktz8866_uke_attrs[] = {
	&dev_attr_uke_dimming_state.attr,
	&dev_attr_uke_fade_ms.attr,
	&dev_attr_uke_wake_curve.attr,
	&dev_attr_uke_fade_state.attr,
	NULL,
};

static umode_t ktz8866_uke_attr_is_visible(struct kobject *kobj,
					struct attribute *attr, int index)
{
	struct ktz8866 *ktz = dev_get_drvdata(kobj_to_dev(kobj));

	return ktz && ktz->uke && !ktz->secondary && ktz->peer && ktz->backlight ?
		attr->mode : 0;
}

static const struct attribute_group ktz8866_uke_group = {
	.attrs = ktz8866_uke_attrs,
	.is_visible = ktz8866_uke_attr_is_visible,
};
__ATTRIBUTE_GROUPS(ktz8866_uke);

struct ktz8866_state {
	unsigned int enable, lsb, msb;
};

#define UKE_BL_MAP_LAST (ARRAY_SIZE(uke_normal_bl_remap) - 1)

static unsigned int ktz8866_uke_code(unsigned int level)
{
	return uke_normal_bl_remap[level * UKE_BL_MAP_LAST / MAX_BRIGHTNESS];
}

static int ktz8866_uke_level(unsigned int code)
{
	unsigned int low = 1, high = MAX_BRIGHTNESS;

	if (code > ktz8866_uke_code(MAX_BRIGHTNESS))
		return -ERANGE;
	if (!code)
		return 0;

	/* Report the upper edge of an OEM quantization plateau. */
	while (low <= high) {
		unsigned int mid = low + (high - low) / 2;

		if (ktz8866_uke_code(mid) <= code)
			low = mid + 1;
		else
			high = mid - 1;
	}
	return high;
}

static int ktz8866_read_state(struct ktz8866 *ktz, struct ktz8866_state *state)
{
	int ret;

	ret = regmap_read(ktz->regmap, BL_EN, &state->enable);
	if (ret)
		return ret;
	/* A reset in progress is never a state that can be restored safely. */
	if (state->enable & BIT(7))
		return -EBUSY;
	ret = regmap_read(ktz->regmap, BL_BRT_LSB, &state->lsb);
	if (ret)
		return ret;
	return regmap_read(ktz->regmap, BL_BRT_MSB, &state->msb);
}

static int ktz8866_write_code(struct ktz8866 *ktz, const struct ktz8866_state *state)
{
	int ret;

	ret = ktz8866_write(ktz, BL_BRT_LSB, state->lsb);
	if (ret)
		return ret;
	return ktz8866_write(ktz, BL_BRT_MSB, state->msb);
}

static int ktz8866_write_state(struct ktz8866 *ktz, const struct ktz8866_state *state)
{
	int ret;

	ret = ktz8866_update_bits(ktz, BL_EN, BL_EN_BIT, state->enable & BL_EN_BIT);
	if (ret)
		return ret;
	return ktz8866_write_code(ktz, state);
}

static bool ktz8866_state_equal(const struct ktz8866_state *a,
				const struct ktz8866_state *b)
{
	return a->enable == b->enable && a->lsb == b->lsb && a->msb == b->msb;
}

static int ktz8866_check_state(struct ktz8866 *ktz, const struct ktz8866_state *expected)
{
	struct ktz8866_state actual;
	int ret = ktz8866_read_state(ktz, &actual);

	if (ret)
		return ret;
	return ktz8866_state_equal(&actual, expected) ? 0 : -EIO;
}

static int ktz8866_uke_brightness(struct ktz8866 *ktz)
{
	struct ktz8866_state primary, secondary;
	int ret;

	ret = ktz8866_read_state(ktz, &primary);
	if (ret)
		return ret;
	ret = ktz8866_read_state(ktz->peer, &secondary);
	if (ret)
		return ret;
	if ((primary.enable & BL_EN_BIT) != (secondary.enable & BL_EN_BIT) ||
	    (primary.lsb & 7) != (secondary.lsb & 7) || primary.msb != secondary.msb)
		return -EIO;
	return primary.enable & BL_EN_BIT ?
		ktz8866_uke_level((primary.msb << 3) | (primary.lsb & 7)) : 0;
}

static int ktz8866_uke_get_brightness(struct backlight_device *backlight_dev)
{
	struct ktz8866 *ktz = bl_get_data(backlight_dev);
	int ret;

	mutex_lock(&ktz->lock);
	ret = ktz8866_uke_brightness(ktz);
	mutex_unlock(&ktz->lock);
	return ret;
}

struct ktz8866_ramp {
	unsigned int cfg, time;
};

static int ktz8866_read_ramp(struct ktz8866 *ktz, struct ktz8866_ramp *ramp)
{
	int ret = regmap_read(ktz->regmap, BL_CFG1, &ramp->cfg);

	if (ret)
		return ret;
	return regmap_read(ktz->regmap, BL_DIMMING, &ramp->time);
}

static int ktz8866_set_ramp(struct ktz8866 *ktz, const struct ktz8866_ramp *ramp)
{
	struct ktz8866_ramp check;
	int ret;

	ret = ktz8866_update_bits(ktz, BL_CFG1, KTZ8866_RAMP_LINEAR,
				  ramp->cfg & KTZ8866_RAMP_LINEAR);
	if (ret)
		return ret;
	ret = ktz8866_write(ktz, BL_DIMMING, ramp->time);
	if (ret)
		return ret;
	ret = ktz8866_read_ramp(ktz, &check);
	if (ret)
		return ret;
	return check.cfg == ramp->cfg && check.time == ramp->time ? 0 : -EIO;
}

/*
 * Only O82 normal DPMS calls opt in. A concurrent sysfs writer, PM notifier
 * or emergency blank must never consume another caller's transition.
 * The backlight core still owns both of its locks and all blanking flags.
 */
static DEFINE_MUTEX(uke_panel_lock);
static struct task_struct *uke_panel_caller;

int ktz8866_uke_panel_power(struct backlight_device *bd, bool on)
{
	int ret;

	mutex_lock(&uke_panel_lock);
	WRITE_ONCE(uke_panel_caller, current);
	ret = on ? backlight_enable(bd) : backlight_disable(bd);
	WRITE_ONCE(uke_panel_caller, NULL);
	mutex_unlock(&uke_panel_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(ktz8866_uke_panel_power);

/* The caller holds the primary lock. Both enable edges follow staging of
 * both chips. The LCD must remain out of DCS sleep during the off ramp.
 */
static int ktz8866_uke_fade(struct ktz8866 *ktz, struct ktz8866_state old[2],
			     struct ktz8866_state next[2], bool on)
{
	struct ktz8866 *pair[] = { ktz, ktz->peer };
	struct ktz8866_ramp saved[2], ramp;
	unsigned int ms = on ? ktz->wake_ms : ktz->sleep_ms;
	unsigned int shift = on ? 4 : 0;
	unsigned int changed = 0;
	int i, ret, err, rollback = 0;

	for (i = 0; i < 2; i++) {
		ret = ktz8866_read_ramp(pair[i], &saved[i]);
		if (ret)
			return ret;
	}
	if ((saved[0].cfg ^ saved[1].cfg) & BL_CFG1_MODE_MASK)
		return -EIO;

	for (i = 0; i < 2; i++) {
		ramp = saved[i];
		/* Shape and brightness mapping are independent (BL_CFG1). */
		if (on && ktz->wake_linear)
			ramp.cfg |= KTZ8866_RAMP_LINEAR;
		else
			ramp.cfg &= ~KTZ8866_RAMP_LINEAR;
		ramp.time &= ~(0xfU << shift);
		ramp.time |= (ilog2(ms) + 1) << shift;
		if (ramp.cfg != saved[i].cfg || ramp.time != saved[i].time) {
			changed |= BIT(i);
			ret = ktz8866_set_ramp(pair[i], &ramp);
			if (ret)
				goto restore;
		}
		if (on) {
			struct ktz8866_state dark = next[i];

			dark.enable &= ~BL_EN_BIT;
			ret = ktz8866_write_state(pair[i], &dark);
			if (!ret)
				ret = ktz8866_check_state(pair[i], &dark);
			if (ret)
				goto restore;
		}
	}

	for (i = 0; i < 2; i++) {
		ret = ktz8866_update_bits(pair[i], BL_EN, BL_EN_BIT,
					  next[i].enable & BL_EN_BIT);
		if (ret)
			goto restore;
	}
	if (!on) {
		/* A late zero write would hide a missed disable on one side.
		 * Check both edges before spending the ramp time in sleep.
		 */
		for (i = 0; i < 2; i++) {
			unsigned int enable;

			ret = regmap_read(pair[i]->regmap, BL_EN, &enable);
			if (!ret && enable != next[i].enable)
				ret = -EIO;
			if (ret)
				goto restore;
		}
		/* Keep the last code valid until both current sinks have faded. */
		fsleep((ms + 2) * 1000);
		for (i = 0; i < 2; i++) {
			ret = ktz8866_write_code(pair[i], &next[i]);
			if (ret)
				goto restore;
		}
	}
	for (i = 0; i < 2; i++) {
		ret = ktz8866_check_state(pair[i], &next[i]);
		if (ret)
			goto restore;
	}
	/* Wake proceeds in hardware, outside the vblank worker. Restore the
	 * previous off delay after normal blank so urgent paths retain it.
	 */
	if (on)
		return 0;
restore:
	for (i = 1; i >= 0; i--) {
		/* A failed transfer can have reached the device. Never turn
		 * the light back on while recovering a failed off transition.
		 */
		if (ret) {
			const struct ktz8866_state *dark = on ? &old[i] : &next[i];

			err = ktz8866_write_state(pair[i], dark);
			if (!err)
				err = ktz8866_check_state(pair[i], dark);
			if (err)
				rollback = err;
		}
		if (!(changed & BIT(i)))
			continue;
		err = ktz8866_set_ramp(pair[i], &saved[i]);
		if (err)
			rollback = err;
	}
	if (rollback)
		dev_err(&ktz->client->dev, "paired ramp recovery failed: %d\n", rollback);
	return rollback ?: ret;
}

static int ktz8866_uke_update_status(struct backlight_device *backlight_dev)
{
	struct ktz8866 *ktz = bl_get_data(backlight_dev);
	struct ktz8866 *devices[] = { ktz, ktz->peer };
	struct ktz8866_state old[2], next[2];
	unsigned int touched = 0;
	const unsigned int min_level = DIV_ROUND_UP(MAX_BRIGHTNESS, UKE_BL_MAP_LAST);
	unsigned int level = backlight_get_brightness(backlight_dev), code;
	int ret, rollback = 0, i;

	if (level > MAX_BRIGHTNESS)
		return -EINVAL;
	/* Use the first lit step in the fitted OEM normal-mode table. */
	if (!backlight_is_blank(backlight_dev) && level < min_level)
		level = min_level;
	code = ktz8866_uke_code(level);
	mutex_lock(&ktz->lock);
	for (i = 0; i < 2; i++) {
		ret = ktz8866_read_state(devices[i], &old[i]);
		if (ret)
			goto unlock;
	}
	for (i = 0; i < 2; i++) {
		next[i] = old[i];
		next[i].enable = (old[i].enable & ~BL_EN_BIT) | (code ? BL_EN_BIT : 0);
		next[i].lsb = (old[i].lsb & ~7) | (code & 7);
		next[i].msb = code >> 3;
	}
	if (READ_ONCE(uke_panel_caller) == current &&
	    !(backlight_dev->props.state & BL_CORE_SUSPENDED) &&
	    !((old[0].enable ^ old[1].enable) & BL_EN_BIT) &&
	    !!(old[0].enable & BL_EN_BIT) != !!code) {
		ret = ktz8866_uke_fade(ktz, old, next, !!code);
		if (ret) {
			ktz->fade_errors++;
		} else if (code) {
			ktz->wakes++;
			ktz->last_wake_ms = ktz->wake_ms;
		} else {
			ktz->sleeps++;
			ktz->last_sleep_ms = ktz->sleep_ms;
		}
		goto unlock;
	}
	for (i = 0; i < 2; i++) {
		/* Adjacent levels can map to the same active hardware code. */
		if (code && ktz8866_state_equal(&old[i], &next[i]))
			continue;
		touched |= BIT(i);
		ret = ktz8866_write_state(devices[i], &next[i]);
		if (ret)
			goto restore;
	}
	if (!touched)
		goto unlock;

	/* Keep the two updates close together, then verify the entire pair. */
	for (i = 0; i < 2; i++) {
		ret = ktz8866_check_state(devices[i], &next[i]);
		if (ret)
			goto restore;
	}
	goto unlock;
restore:
	/* A failed transfer may have reached the chip. Check both snapshots. */
	for (i = 1; i >= 0; i--) {
		int error = 0;

		if (touched & BIT(i))
			error = ktz8866_write_state(devices[i], &old[i]);
		if (!error)
			error = ktz8866_check_state(devices[i], &old[i]);
		if (error)
			rollback = error;
	}
	if (rollback) {
		dev_err(&ktz->client->dev, "paired brightness rollback failed: %d\n", rollback);
		ret = rollback;
	}
unlock:
	if (!ret)
		ktz8866_uke_note_light(code);
	else if (rollback)
		ktz8866_uke_note_light(0);
	if (!ret && !backlight_is_blank(backlight_dev))
		backlight_dev->props.brightness = level;
	mutex_unlock(&ktz->lock);
	return ret;
}

static const struct backlight_ops ktz8866_uke_backlight_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = ktz8866_uke_update_status,
	.get_brightness = ktz8866_uke_get_brightness,
};

static void ktz8866_put_peer(void *data)
{
	put_device(data);
}

static int ktz8866_uke_probe(struct ktz8866 *ktz)
{
	struct backlight_properties props = { .type = BACKLIGHT_RAW,
		.max_brightness = MAX_BRIGHTNESS, .scale = BACKLIGHT_SCALE_NON_LINEAR };
	struct i2c_client *peer;
	struct device_node *node;
	unsigned int id, primary_cfg, peer_cfg;
	int ret;

	if (ktz->client->addr != 0x11)
		return -EINVAL;
	ret = regmap_read(ktz->regmap, DEVICE_ID, &id);
	if (ret)
		return ret;
	if ((id & 0xf8) != 0x20)
		return -ENODEV;
	if (ktz->secondary)
		return 0;
	node = of_parse_phandle(ktz->client->dev.of_node, "xiaomi,secondary", 0);
	if (!node)
		return -EINVAL;
	peer = of_find_i2c_device_by_node(node);
	of_node_put(node);
	if (!peer)
		return -EPROBE_DEFER;
	if (peer == ktz->client) {
		put_device(&peer->dev);
		return -EINVAL;
	}
	device_lock(&peer->dev);
	if (!device_is_bound(&peer->dev)) {
		device_unlock(&peer->dev);
		put_device(&peer->dev);
		return -EPROBE_DEFER;
	}
	ktz->peer = i2c_get_clientdata(peer);
	if (!ktz->peer || !ktz->peer->secondary || peer->addr != 0x11) {
		device_unlock(&peer->dev);
		put_device(&peer->dev);
		return -EINVAL;
	}
	ret = devm_add_action_or_reset(&ktz->client->dev, ktz8866_put_peer, &peer->dev);
	if (ret) {
		device_unlock(&peer->dev);
		return ret;
	}
	if (!device_link_add(&ktz->client->dev, &peer->dev, DL_FLAG_AUTOREMOVE_CONSUMER)) {
		device_unlock(&peer->dev);
		return -ENOMEM;
	}
	device_unlock(&peer->dev);
	ret = regmap_read(ktz->regmap, BL_CFG1, &primary_cfg);
	if (ret)
		return ret;
	ret = regmap_read(ktz->peer->regmap, BL_CFG1, &peer_cfg);
	if (ret)
		return ret;
	if ((primary_cfg & 0xd) != (peer_cfg & 0xd))
		return -EINVAL;
	ret = ktz8866_uke_brightness(ktz);
	if (ret < 0)
		return ret;
	dev_info(&ktz->client->dev,
		 "Uke display boot: paired backlight inherited brightness=%d\n", ret);
	ktz->wake_ms = 128;
	ktz->wake_linear = true;
	ktz->sleep_ms = 256;
	ktz8866_uke_note_light(ktz8866_uke_code(ret));
	props.brightness = ret;
	ktz->backlight = devm_backlight_device_register(&ktz->client->dev, "uke-backlight",
		&ktz->client->dev, ktz, &ktz8866_uke_backlight_ops, &props);
	return PTR_ERR_OR_ZERO(ktz->backlight);
}

static int ktz8866_backlight_update_status(struct backlight_device *backlight_dev)
{
	struct ktz8866 *ktz = bl_get_data(backlight_dev);
	unsigned int brightness = backlight_get_brightness(backlight_dev);
	int ret;

	if (!ktz->led_on && brightness > 0) {
		ret = ktz8866_update_bits(ktz, BL_EN, BL_EN_BIT, BL_EN_BIT);
		if (ret)
			return ret;
		ktz->led_on = true;
	} else if (brightness == 0) {
		ret = ktz8866_update_bits(ktz, BL_EN, BL_EN_BIT, 0);
		if (ret)
			return ret;
		ktz->led_on = false;
	}

	/* Set brightness */
	ret = ktz8866_write(ktz, BL_BRT_LSB, brightness & 0x7);
	if (ret)
		return ret;

	return ktz8866_write(ktz, BL_BRT_MSB, (brightness >> 3) & 0xFF);
}

static const struct backlight_ops ktz8866_backlight_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = ktz8866_backlight_update_status,
};

static int ktz8866_init(struct ktz8866 *ktz)
{
	unsigned int val = 0;
	int ret;

	if (!of_property_read_u32(ktz->client->dev.of_node, "current-num-sinks", &val))
		ret = ktz8866_write(ktz, BL_EN, BIT(val) - 1);
	else
		/* Enable all 6 current sinks if the number of current sinks isn't specified. */
		ret = ktz8866_write(ktz, BL_EN, BIT(6) - 1);
	if (ret)
		return ret;

	if (!of_property_read_u32(ktz->client->dev.of_node, "kinetic,current-ramp-delay-ms", &val)) {
		if (val <= 128)
			ret = ktz8866_write(ktz, BL_CFG2, BIT(7) | (ilog2(val) << 3) | PWM_HYST);
		else
			ret = ktz8866_write(ktz, BL_CFG2, BIT(7) | ((5 + val / 64) << 3) | PWM_HYST);
		if (ret)
			return ret;
	}

	if (!of_property_read_u32(ktz->client->dev.of_node, "kinetic,led-enable-ramp-delay-ms", &val)) {
		if (val == 0)
			ret = ktz8866_write(ktz, BL_DIMMING, 0);
		else {
			unsigned int ramp_off_time = ilog2(val) + 1;
			unsigned int ramp_on_time = ramp_off_time << 4;
			ret = ktz8866_write(ktz, BL_DIMMING, ramp_on_time | ramp_off_time);
		}
		if (ret)
			return ret;
	}

	if (of_property_read_bool(ktz->client->dev.of_node, "kinetic,enable-lcd-bias"))
		return ktz8866_write(ktz, LCD_BIAS_CFG1, LCD_BIAS_EN);

	return 0;
}

static int ktz8866_probe(struct i2c_client *client)
{
	struct backlight_device *backlight_dev;
	struct backlight_properties props;
	struct ktz8866 *ktz;
	int ret = 0;

	ktz = devm_kzalloc_obj(&client->dev, *ktz);
	if (!ktz)
		return -ENOMEM;

	ktz->client = client;
	mutex_init(&ktz->lock);
	ktz->uke = of_device_is_compatible(client->dev.of_node, "xiaomi,uke-ktz8866-primary") ||
		of_device_is_compatible(client->dev.of_node, "xiaomi,uke-ktz8866-secondary");
	ktz->secondary = of_device_is_compatible(client->dev.of_node, "xiaomi,uke-ktz8866-secondary");
	ktz->regmap = devm_regmap_init_i2c(client, &ktz8866_regmap_config);
	if (IS_ERR(ktz->regmap))
		return dev_err_probe(&client->dev, PTR_ERR(ktz->regmap), "failed to init regmap\n");
	i2c_set_clientdata(client, ktz);
	/* Uke adopts the lit firmware setup; no reset, GPIO, bias or default-level writes. */
	if (ktz->uke) {
		ret = ktz8866_uke_probe(ktz);
		if (ret)
			return dev_err_probe(&client->dev, ret, "paired backlight probe\n");
		return 0;
	}

	ret = devm_regulator_get_enable(&client->dev, "vddpos");
	if (ret)
		return dev_err_probe(&client->dev, ret, "get regulator vddpos failed\n");
	ret = devm_regulator_get_enable(&client->dev, "vddneg");
	if (ret)
		return dev_err_probe(&client->dev, ret, "get regulator vddneg failed\n");

	ktz->enable_gpio = devm_gpiod_get_optional(&client->dev, "enable", GPIOD_OUT_HIGH);
	if (IS_ERR(ktz->enable_gpio))
		return PTR_ERR(ktz->enable_gpio);

	memset(&props, 0, sizeof(props));
	props.type = BACKLIGHT_RAW;
	props.max_brightness = MAX_BRIGHTNESS;
	props.brightness = DEFAULT_BRIGHTNESS;
	props.scale = BACKLIGHT_SCALE_LINEAR;

	backlight_dev = devm_backlight_device_register(&client->dev, "ktz8866-backlight",
					&client->dev, ktz, &ktz8866_backlight_ops, &props);
	if (IS_ERR(backlight_dev))
		return dev_err_probe(&client->dev, PTR_ERR(backlight_dev),
				"failed to register backlight device\n");

	ret = ktz8866_init(ktz);
	if (ret)
		return dev_err_probe(&client->dev, ret, "backlight initialization failed\n");

	ktz->backlight = backlight_dev;
	return backlight_update_status(backlight_dev);
}

static void ktz8866_remove(struct i2c_client *client)
{
	struct ktz8866 *ktz = i2c_get_clientdata(client);
	struct backlight_device *backlight_dev = ktz->backlight;

	if (ktz->uke) {
		if (backlight_dev)
			ktz8866_uke_note_light(0);
		return;
	}
	backlight_dev->props.brightness = 0;
	backlight_update_status(backlight_dev);
}

static const struct i2c_device_id ktz8866_ids[] = {
	{ .name = "ktz8866" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ktz8866_ids);

static const struct of_device_id ktz8866_match_table[] = {
	{ .compatible = "xiaomi,uke-ktz8866-primary" },
	{ .compatible = "xiaomi,uke-ktz8866-secondary" },
	{
		.compatible = "kinetic,ktz8866",
	},
	{},
};
MODULE_DEVICE_TABLE(of, ktz8866_match_table);

static struct i2c_driver ktz8866_driver = {
	.driver = {
		.name = "ktz8866",
		.of_match_table = ktz8866_match_table,
		.dev_groups = ktz8866_uke_groups,
	},
	.probe = ktz8866_probe,
	.remove = ktz8866_remove,
	.id_table = ktz8866_ids,
};

module_i2c_driver(ktz8866_driver);

MODULE_DESCRIPTION("Kinetic KTZ8866 Backlight Driver");
MODULE_AUTHOR("Jianhua Lu <lujianhua000@gmail.com>");
MODULE_LICENSE("GPL");
