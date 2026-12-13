/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

struct device_attribute;
struct ssc_controller;
struct ssc_sensor {
	struct ssc_controller *controller;
};

enum {
	SSC_FRONT_LIGHT = 3,
	SSC_REAR_LIGHT = 4,
	SSC_SENSOR_COUNT = 12,
};

struct ssc_controller {
	struct ssc_sensor sensor[SSC_SENSOR_COUNT];
	struct {
		void *iio;
	} dual;
};

struct device {
	struct ssc_sensor *sensor;
};

#define dev_to_iio_dev(dev) (dev)
#define iio_priv(dev) (&(dev)->sensor)

static int sysfs_emit(char *buf, const char *format, ...)
{
	va_list args;
	int length;

	va_start(args, format);
	length = vsnprintf(buf, 8, format, args);
	va_end(args);
	return length;
}

#include "ssc-dual-light-membership.inc"

int main(void)
{
	struct ssc_controller controller = { 0 };
	struct device dev;
	char value[8];
	size_t i;

	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *sensor = &controller.sensor[i];
		const bool member = i == SSC_FRONT_LIGHT || i == SSC_REAR_LIGHT;

		sensor->controller = &controller;
		dev.sensor = sensor;
		controller.dual.iio = NULL;
		assert(ssc_dual_light_member_show(&dev, NULL, value) == 2);
		assert(strcmp(value, "0\n") == 0);
		controller.dual.iio = &controller;
		assert(ssc_dual_light_member_show(&dev, NULL, value) == 2);
		assert(strcmp(value, member ? "1\n" : "0\n") == 0);
	}
	puts("Native SSC pair membership passed for every raw device with and without the pair.");
}
