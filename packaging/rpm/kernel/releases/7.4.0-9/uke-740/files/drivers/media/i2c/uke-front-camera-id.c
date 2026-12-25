// SPDX-License-Identifier: GPL-2.0-only
#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/sysfs.h>

#include "uke-front-camera-resources.h"

struct uke_front_camera_sample {
	bool attempted;
	int result;
	u16 id;
};

struct uke_front_camera_id {
	struct uke_front_sensor_power power;
	struct mutex lock;
	struct uke_front_camera_sample oem;
	struct uke_front_camera_sample paged;
};

static int uke_front_camera_read_id(struct i2c_client *client,
				    struct uke_front_camera_id *sensor,
				    struct uke_front_camera_sample *sample,
				    bool paged)
{
	struct uke_front_sensor_power *power = &sensor->power;
	struct device *dev = &client->dev;
	void *resources;
	int ret;

	if (power->fault)
		return power->fault;
	resources = devres_open_group(dev, NULL, GFP_KERNEL);
	if (!resources)
		return -ENOMEM;

	ret = uke_front_camera_get_resources(power);
	if (ret)
		goto release;

	sample->attempted = true;
	ret = uke_front_sensor_identify(client, power, paged, &sample->id);
	sample->result = ret;
	if (power->fault) {
		devres_remove_group(dev, resources);
		dev_err(dev, "front camera power ownership retained after error %d\n", power->fault);
		return ret;
	}

release:
	devres_release_group(dev, resources);
	return ret == -EPROBE_DEFER ? -EAGAIN : ret;
}

static ssize_t uke_front_camera_id_show(struct device *dev, char *buf, bool paged)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct uke_front_camera_id *sensor = i2c_get_clientdata(client);
	struct uke_front_camera_sample *sample = paged ? &sensor->paged : &sensor->oem;
	int ret;

	guard(mutex)(&sensor->lock);

	ret = sample->attempted ? sample->result :
		uke_front_camera_read_id(client, sensor, sample, paged);
	if (ret)
		return ret;
	return sysfs_emit(buf, "0x%04x\n", sample->id);
}

static ssize_t sensor_id_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	return uke_front_camera_id_show(dev, buf, false);
}

static ssize_t paged_sensor_id_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	return uke_front_camera_id_show(dev, buf, true);
}

static DEVICE_ATTR(sensor_id, 0400, sensor_id_show, NULL);
static DEVICE_ATTR(paged_sensor_id, 0400, paged_sensor_id_show, NULL);

static struct attribute *uke_front_camera_attrs[] = {
	&dev_attr_sensor_id.attr,
	&dev_attr_paged_sensor_id.attr,
	NULL,
};

ATTRIBUTE_GROUPS(uke_front_camera);

static int uke_front_camera_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct uke_front_camera_id *sensor;
	int ret;

	ret = uke_front_camera_check_bus(client);
	if (ret)
		return ret;
	ret = uke_front_sensor_pins_graph(dev);
	if (ret)
		return ret;

	sensor = devm_kzalloc(dev, sizeof(*sensor), GFP_KERNEL);
	if (!sensor)
		return -ENOMEM;

	mutex_init(&sensor->lock);
	sensor->power.sensor = dev;
	i2c_set_clientdata(client, sensor);
	return 0;
}

static const struct of_device_id uke_front_camera_of_match[] = {
	{ .compatible = "xiaomi,uke-front-camera-identify" },
	{ }
};

static struct i2c_driver uke_front_camera_driver = {
	.driver = {
		.name = "uke-front-camera-identify",
		.of_match_table = uke_front_camera_of_match,
		.suppress_bind_attrs = true,
		.dev_groups = uke_front_camera_groups,
	},
	.probe = uke_front_camera_probe,
};

builtin_i2c_driver(uke_front_camera_driver);
