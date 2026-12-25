/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_REAR_CAMERA_RESOURCES_H
#define UKE_REAR_CAMERA_RESOURCES_H

#include <dt-bindings/gpio/gpio.h>
#include <linux/of_address.h>

#include "uke-rear-camera-power.h"

static bool uke_rear_camera_check_bus(struct i2c_client *client)
{
	struct device_node *sensor = client->dev.of_node;
	struct device_node *bus = client->adapter->dev.of_node;
	struct device_node *parent __free(device_node) = of_get_parent(sensor);
	struct device_node *cci __free(device_node) = of_get_parent(bus);
	struct resource registers;
	u32 master, frequency;

	return of_machine_is_compatible("xiaomi,uke") &&
	       of_machine_is_compatible("qcom,sm7675") &&
	       sensor && !of_node_check_flag(sensor, OF_DYNAMIC) &&
	       bus && parent == bus && cci && client->addr == 0x10 &&
	       !(client->flags & I2C_CLIENT_TEN) &&
	       i2c_check_functionality(client->adapter, I2C_FUNC_I2C) &&
	       of_node_name_eq(bus, "i2c-bus") &&
	       !of_property_read_u32(bus, "reg", &master) && master == 1 &&
	       !of_property_read_u32(bus, "clock-frequency", &frequency) && frequency == 400000 &&
	       of_device_is_compatible(cci, "qcom,sm7675-cci") &&
	       !of_address_to_resource(cci, 0, &registers) &&
	       registers.start == 0x0ac15000 && resource_size(&registers) == 0x1000;
}

static bool uke_rear_camera_pin_matches(struct device_node *sensor, struct device_node *tlmm,
					const char *property, int index, const char *name)
{
	struct device_node *pin __free(device_node) = of_parse_phandle(sensor, property, index);
	struct device_node *parent __free(device_node) = of_get_parent(pin);

	return parent && parent == tlmm && of_node_name_eq(pin, name);
}

static int uke_rear_camera_check_pins(struct device_node *sensor)
{
	struct of_phandle_args gpio;
	struct resource tlmm;
	int ret;

	if (of_property_count_strings(sensor, "pinctrl-names") != 2 ||
	    of_property_match_string(sensor, "pinctrl-names", "sensor-active") != 0 ||
	    of_property_match_string(sensor, "pinctrl-names", "sensor-parked") != 1 ||
	    of_property_count_u32_elems(sensor, "pinctrl-0") != 2 ||
	    of_property_count_u32_elems(sensor, "pinctrl-1") != 2 ||
	    of_count_phandle_with_args(sensor, "reset-gpios", "#gpio-cells") != 1)
		return -EINVAL;

	ret = of_parse_phandle_with_args(sensor, "reset-gpios", "#gpio-cells", 0, &gpio);
	if (ret)
		return ret;
	if (gpio.args_count != 2 || gpio.args[0] != 14 || gpio.args[1] != GPIO_ACTIVE_LOW ||
	    !of_device_is_compatible(gpio.np, "qcom,cliffs-pinctrl") ||
	    of_address_to_resource(gpio.np, 0, &tlmm) || tlmm.start != 0x0f000000 ||
	    !uke_rear_camera_pin_matches(sensor, gpio.np, "pinctrl-0", 0, "cam_sensor_mclk0_active") ||
	    !uke_rear_camera_pin_matches(sensor, gpio.np, "pinctrl-0", 1, "cam_sensor_wide_active_rst") ||
	    !uke_rear_camera_pin_matches(sensor, gpio.np, "pinctrl-1", 0, "cam_sensor_mclk0_suspend") ||
	    !uke_rear_camera_pin_matches(sensor, gpio.np, "pinctrl-1", 1, "cam_sensor_wide_suspend_rst"))
		ret = -EINVAL;
	of_node_put(gpio.np);
	return ret;
}

static int uke_rear_camera_get_supplies(struct device *dev,
					struct uke_rear_camera_power *power)
{
	unsigned int rail;

	for (rail = 0; rail < UKE_REAR_SUPPLY_COUNT; rail++) {
		const char *property = uke_rear_supply_spec[rail].property;
		struct device_node *supply __free(device_node) = NULL;
		const char *name;

		if (of_property_count_u32_elems(dev->of_node, property) != 1)
			return -EINVAL;

		supply = of_parse_phandle(dev->of_node, property, 0);
		if (!supply || of_property_read_string(supply, "regulator-name", &name) ||
		    strcmp(name, uke_rear_supply_spec[rail].provider))
			return -EINVAL;

		power->supplies[rail] = devm_regulator_get_optional(dev, uke_rear_supply_spec[rail].name);
		if (IS_ERR(power->supplies[rail]))
			return PTR_ERR(power->supplies[rail]);
	}
	return 0;
}

static int uke_rear_camera_get_resources(struct device *dev,
					 struct uke_rear_camera_power *power)
{
	int ret;

	ret = uke_rear_camera_get_supplies(dev, power);
	if (ret)
		return ret;

	power->clock = uke_camera_sensor_clock_get(dev, CAM_CC_MCLK0_CLK,
						  "uke-rear-camera-domain");
	if (IS_ERR(power->clock))
		return PTR_ERR(power->clock);

	power->pinctrl = devm_pinctrl_get(dev);
	if (IS_ERR(power->pinctrl))
		return PTR_ERR(power->pinctrl);
	power->active = pinctrl_lookup_state(power->pinctrl, "sensor-active");
	if (IS_ERR(power->active))
		return PTR_ERR(power->active);
	power->parked = pinctrl_lookup_state(power->pinctrl, "sensor-parked");
	if (IS_ERR(power->parked))
		return PTR_ERR(power->parked);
	power->reset = devm_gpiod_get(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(power->reset))
		return PTR_ERR(power->reset);

	return gpiod_is_active_low(power->reset) ? 0 : -EINVAL;
}

#endif
