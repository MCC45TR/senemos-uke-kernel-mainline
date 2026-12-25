/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_REAR_CAMERA_POWER_H
#define UKE_REAR_CAMERA_POWER_H

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/limits.h>
#include <linux/pinctrl/consumer.h>
#include <linux/regulator/consumer.h>
#include <linux/unaligned.h>

#include "uke-camera-sensor-clock.h"

enum uke_rear_supply {
	UKE_REAR_BOB,
	UKE_REAR_CUSTOM,
	UKE_REAR_VANA,
	UKE_REAR_VDIG,
	UKE_REAR_VIO,
	UKE_REAR_SUPPLY_COUNT,
};

static const struct {
	const char *name;
	const char *property;
	const char *provider;
	int microvolts;
	int microamps;
} uke_rear_supply_spec[UKE_REAR_SUPPLY_COUNT] = {
	[UKE_REAR_BOB] = { "bob", "bob-supply", "pmxr2230_bob", 3296000, 103000 },
	[UKE_REAR_CUSTOM] = { "custom", "custom-supply", "pmxr2230_s2", 1256000, 454000 },
	[UKE_REAR_VANA] = { "vana", "vana-supply", "camera_wide_avdd_ldo", 2800000, 102000 },
	[UKE_REAR_VDIG] = { "vdig", "vdig-supply", "pmr735a_l6", 1200000, 130000 },
	[UKE_REAR_VIO] = { "vio", "vio-supply", "pmxr2230_l20", 1800000, 106000 },
};

struct uke_rear_camera_power {
	struct uke_camera_sensor_clock *clock;
	struct pinctrl *pinctrl;
	struct pinctrl_state *active;
	struct pinctrl_state *parked;
	struct gpio_desc *reset;
	struct regulator *supplies[UKE_REAR_SUPPLY_COUNT];
	unsigned long voltage_votes;
	unsigned long load_votes;
	unsigned long enabled;
	bool pins_active;
	bool reset_configured;
	int fault;
};

static int uke_rear_rail_enable(struct uke_rear_camera_power *power, unsigned int rail)
{
	struct regulator *supply = power->supplies[rail];
	int voltage = uke_rear_supply_spec[rail].microvolts;
	int ret;

	ret = regulator_set_voltage(supply, voltage, voltage);
	if (ret)
		return ret;
	power->voltage_votes |= BIT(rail);
	ret = regulator_set_load(supply, uke_rear_supply_spec[rail].microamps);
	if (ret)
		return ret;
	power->load_votes |= BIT(rail);
	ret = regulator_enable(supply);
	if (!ret)
		power->enabled |= BIT(rail);
	return ret;
}

static int uke_rear_rail_disable(struct uke_rear_camera_power *power, unsigned int rail)
{
	struct regulator *supply = power->supplies[rail];
	int ret;

	if (power->enabled & BIT(rail)) {
		ret = regulator_disable(supply);
		if (ret)
			return ret;
		power->enabled &= ~BIT(rail);
	}
	if (power->load_votes & BIT(rail)) {
		ret = regulator_set_load(supply, 0);
		if (ret)
			return ret;
		power->load_votes &= ~BIT(rail);
	}
	if (power->voltage_votes & BIT(rail)) {
		ret = regulator_set_voltage(supply, 0, INT_MAX);
		if (ret)
			return ret;
		power->voltage_votes &= ~BIT(rail);
	}
	return 0;
}

static int uke_rear_camera_power_off(struct uke_rear_camera_power *power)
{
	int ret, clock_ret;
	unsigned int rail;

	/* Stop MCLK before asserting reset, even when domain teardown fails. */
	clock_ret = uke_camera_sensor_clock_off(power->clock);
	if (power->reset_configured) {
		ret = gpiod_direction_output(power->reset, 1);
		if (ret)
			goto fault;
		fsleep(2000);
		power->reset_configured = false;
	}
	if (clock_ret) {
		ret = clock_ret;
		goto fault;
	}
	for (rail = UKE_REAR_SUPPLY_COUNT; rail-- > 0;) {
		ret = uke_rear_rail_disable(power, rail);
		if (ret)
			goto fault;
	}
	if (power->pins_active) {
		ret = pinctrl_select_state(power->pinctrl, power->parked);
		if (ret)
			goto fault;
		power->pins_active = false;
	}
	return 0;

fault:
	/* Preserve dependent votes and ownership until the next boot. */
	power->fault = ret;
	return ret;
}

static int uke_rear_camera_power_on(struct uke_rear_camera_power *power)
{
	unsigned int rail;
	int ret, cleanup;

	if (power->fault)
		return power->fault;
	ret = qcom_sm7675_camcc_status();
	if (ret)
		return ret;

	power->pins_active = true;
	ret = pinctrl_select_state(power->pinctrl, power->active);
	if (ret)
		goto unwind;

	for (rail = UKE_REAR_BOB; rail <= UKE_REAR_CUSTOM; rail++) {
		ret = uke_rear_rail_enable(power, rail);
		if (ret)
			goto unwind;
		fsleep(1000);
	}

	power->reset_configured = true;
	ret = gpiod_direction_output(power->reset, 1);
	if (ret)
		goto unwind;
	fsleep(2000);

	for (rail = UKE_REAR_VANA; rail < UKE_REAR_SUPPLY_COUNT; rail++) {
		ret = uke_rear_rail_enable(power, rail);
		if (ret)
			goto unwind;
	}
	ret = uke_camera_sensor_clock_on(power->clock);
	if (ret)
		goto unwind;
	fsleep(10000);
	ret = gpiod_direction_output(power->reset, 0);
	if (ret)
		goto unwind;
	fsleep(2000);
	return 0;

unwind:
	cleanup = uke_rear_camera_power_off(power);
	return cleanup ?: ret;
}

struct uke_rear_camera_sample {
	int oem_result;
	int model_result;
	u16 oem_id;
	u32 model_id;
};

static int uke_rear_camera_read_register(struct i2c_client *client, u16 reg,
					u8 *data, unsigned int length)
{
	u8 address[2] = { reg >> 8, reg };
	struct i2c_msg messages[] = {
		{ .addr = client->addr, .len = sizeof(address), .buf = address },
		{ .addr = client->addr, .flags = I2C_M_RD, .len = length, .buf = data },
	};
	const int count = ARRAY_SIZE(messages);
	int ret = i2c_transfer(client->adapter, messages, count);

	if (ret == count)
		return 0;
	return ret < 0 ? ret : -EIO;
}

static void uke_rear_camera_read_ids(struct i2c_client *client,
				    struct uke_rear_camera_sample *sample)
{
	u8 data[3];

	sample->oem_result = uke_rear_camera_read_register(client, 0x300b, data, 2);
	sample->model_result = sample->oem_result;
	if (!sample->oem_result) {
		sample->oem_id = get_unaligned_be16(data);
		sample->model_result = -ENODEV;
		if (sample->oem_id == 0x0d42) {
			sample->model_result = uke_rear_camera_read_register(client, 0x300a, data, 3);
			if (!sample->model_result)
				sample->model_id = get_unaligned_be24(data);
		}
	}
}

static inline int uke_rear_camera_sample(struct i2c_client *client,
					 struct uke_rear_camera_power *power,
					 struct uke_rear_camera_sample *sample)
{
	int ret;

	ret = uke_rear_camera_power_on(power);
	if (ret)
		return ret;
	uke_rear_camera_read_ids(client, sample);
	/* Retry only a timed-out probe read, still under the same power vote.
	 * Never replay a write, a mismatched ID or a failed controller reset.
	 */
	if (sample->oem_result == -ETIMEDOUT || sample->model_result == -ETIMEDOUT) {
		dev_warn(&client->dev, "retrying rear identity after CCI timeout\n");
		*sample = (struct uke_rear_camera_sample){};
		uke_rear_camera_read_ids(client, sample);
	}
	return uke_rear_camera_power_off(power);
}

#endif
