// SPDX-License-Identifier: GPL-2.0-only
#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/sysfs.h>

#include "uke-rear-camera-resources.h"

struct uke_rear_camera_id {
	struct uke_rear_camera_power power;
	struct uke_rear_camera_sample sample;
	struct mutex lock;
	bool attempted;
	int result;
};

static int uke_rear_camera_identify(struct device *dev, struct uke_rear_camera_id *sensor)
{
	struct uke_rear_camera_power *power = &sensor->power;
	void *resources;
	int ret;

	if (sensor->attempted)
		return sensor->result;

	resources = devres_open_group(dev, NULL, GFP_KERNEL);
	if (!resources)
		return -ENOMEM;

	ret = uke_rear_camera_get_resources(dev, power);
	if (!ret) {
		sensor->attempted = true;
		ret = uke_rear_camera_sample(to_i2c_client(dev), power, &sensor->sample);
		sensor->result = ret;
	}
	if (power->fault) {
		devres_remove_group(dev, resources);
		dev_err(dev, "rear camera power ownership retained after error %d\n", power->fault);
	} else {
		devres_release_group(dev, resources);
	}

	return ret == -EPROBE_DEFER ? -EAGAIN : ret;
}

static ssize_t sensor_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uke_rear_camera_id *sensor = i2c_get_clientdata(to_i2c_client(dev));
	int ret;

	guard(mutex)(&sensor->lock);
	ret = uke_rear_camera_identify(dev, sensor);
	if (ret)
		return ret;
	if (sensor->sample.oem_result)
		return sensor->sample.oem_result;
	return sysfs_emit(buf, "0x%04x\n", sensor->sample.oem_id);
}

static ssize_t model_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uke_rear_camera_id *sensor = i2c_get_clientdata(to_i2c_client(dev));
	int ret;

	guard(mutex)(&sensor->lock);
	ret = uke_rear_camera_identify(dev, sensor);
	if (ret)
		return ret;
	if (sensor->sample.model_result)
		return sensor->sample.model_result;
	return sysfs_emit(buf, "0x%06x\n", sensor->sample.model_id);
}

static DEVICE_ATTR(sensor_id, 0400, sensor_id_show, NULL);
static DEVICE_ATTR(model_id, 0400, model_id_show, NULL);

static struct attribute *uke_rear_camera_attrs[] = {
	&dev_attr_sensor_id.attr,
	&dev_attr_model_id.attr,
	NULL,
};

ATTRIBUTE_GROUPS(uke_rear_camera);

static int uke_rear_camera_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct uke_rear_camera_id *sensor;
	int ret;

	if (!uke_rear_camera_check_bus(client))
		return -ENODEV;
	ret = uke_rear_camera_check_pins(dev->of_node);
	if (ret)
		return ret;

	sensor = devm_kzalloc(dev, sizeof(*sensor), GFP_KERNEL);
	if (!sensor)
		return -ENOMEM;
	mutex_init(&sensor->lock);
	i2c_set_clientdata(client, sensor);
	return 0;
}

static const struct of_device_id uke_rear_camera_of_match[] = {
	{ .compatible = "xiaomi,uke-rear-camera-identify" },
	{ }
};

static struct i2c_driver uke_rear_camera_driver = {
	.driver = {
		.name = "uke-rear-camera-identify",
		.of_match_table = uke_rear_camera_of_match,
		.suppress_bind_attrs = true,
		.dev_groups = uke_rear_camera_groups,
	},
	.probe = uke_rear_camera_probe,
};

builtin_i2c_driver(uke_rear_camera_driver);
