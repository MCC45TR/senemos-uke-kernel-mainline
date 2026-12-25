// SPDX-License-Identifier: GPL-2.0-only
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/iio/uke-ssc-flicker.h>
#include <linux/mutex.h>
#ifdef __KERNEL__
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/timekeeping.h>
#endif
#include <linux/slab.h>
#include <linux/v4l2-controls.h>
#include <media/uke-camera-flicker.h>
#include <media/uke-camera-flicker-queue.h>

#include "uke-camera-flicker-rust.h"

struct uke_camera_flicker {
	struct uke_camera_flicker_client client;
	struct device *supplier;
	struct mutex lock;
	struct uke_camera_flicker_queue *queue;
	struct uke_camera_flicker_sensor sensors[2];
	void *state;
	u64 sample_epoch;
};

struct uke_camera_flicker_call {
	struct uke_camera_flicker *flicker;
	int locked_route;
	u64 epoch;
	bool pending_exposure;
};

static const struct uke_camera_flicker_client_ops uke_camera_flicker_client_ops;

static int uke_flicker_source_start(void *context)
{
	struct uke_camera_flicker_call *call = context;

	return uke_camera_flicker_queue_start(call->flicker->queue);
}

static void uke_flicker_source_stop(void *context)
{
	struct uke_camera_flicker_call *call = context;

	uke_camera_flicker_queue_stop(call->flicker->queue);
}

static int uke_flicker_set_frequency(void *context, u32 route, u32 optical_hz)
{
	struct uke_camera_flicker_call *call = context;
	struct uke_camera_flicker *flicker = call->flicker;
	const struct uke_camera_flicker_sensor *sensor;
	int ret;

	lockdep_assert_held(&flicker->lock);
	if (route > UKE_FLICKER_REAR)
		return -EINVAL;
	sensor = &flicker->sensors[route];
	if (!sensor->control_lock)
		return -ENODEV;
	if (call->locked_route == (int)route) {
		lockdep_assert_held(sensor->control_lock);
		return sensor->set_frequency(sensor->context, optical_hz, call->pending_exposure);
	}
	/*
	 * V4L2 control entry points take the sensor mutex before the shared
	 * mutex. The worker may take a sensor mutex here only without waiting.
	 */
	if (!mutex_trylock(sensor->control_lock))
		return -EAGAIN;
	if (uke_camera_flicker_queue_current(flicker->queue, call->epoch))
		ret = sensor->set_frequency(sensor->context, optical_hz, false);
	else
		ret = -EAGAIN;
	mutex_unlock(sensor->control_lock);
	return ret;
}

static struct uke_flicker_ops uke_flicker_operations(struct uke_camera_flicker_call *call)
{
	return (struct uke_flicker_ops) {
		.context = call,
		.start = uke_flicker_source_start,
		.stop = uke_flicker_source_stop,
		.shutter = uke_flicker_set_frequency,
	};
}

static void uke_flicker_receive(void *context, const u8 *sample, u64 epoch)
{
	struct uke_camera_flicker *flicker = context;
	struct uke_camera_flicker_call call = { .flicker = flicker, .locked_route = -1, .epoch = epoch };
	const struct uke_flicker_ops ops = uke_flicker_operations(&call);
	u32 route;

	mutex_lock(&flicker->lock);
	if (!uke_camera_flicker_queue_current(flicker->queue, epoch))
		goto unlock;
	flicker->sample_epoch = epoch;
	if (!sample) {
		uke_flicker_discontinuity(flicker->state);
		goto unlock;
	}
	if (uke_flicker_ingest(flicker->state, sample, UKE_SSC_FLICKER_SCAN_BYTES) < 0)
		goto unlock;
	for (route = UKE_FLICKER_FRONT; route <= UKE_FLICKER_REAR; route++) {
		int ret;

		/* The preceding sensor may have waited for I2C. */
		uke_flicker_expire(flicker->state, ktime_get_boottime_ns());
		ret = uke_flicker_apply(flicker->state, &ops, route);

		if (ret && ret != -EAGAIN)
			dev_warn_ratelimited(flicker->supplier,
					     "Camera %u flicker exposure update failed: %d\n", route, ret);
	}
unlock:
	mutex_unlock(&flicker->lock);
}

static struct uke_camera_flicker *
uke_camera_flicker_alloc(struct device *supplier,
			 const struct uke_camera_flicker_calibration *calibration)
{
	struct uke_camera_flicker *flicker;
	size_t bytes;
	int ret;

	if (IS_ERR_OR_NULL(supplier) || !calibration)
		return ERR_PTR(-EINVAL);
	flicker = kzalloc(sizeof(*flicker), GFP_KERNEL);
	if (!flicker)
		return ERR_PTR(-ENOMEM);
	mutex_init(&flicker->lock);
	flicker->supplier = supplier;
	bytes = uke_flicker_state_size();
	flicker->state = kmalloc(bytes, GFP_KERNEL);
	if (!flicker->state) {
		ret = -ENOMEM;
		goto free_controller;
	}
	ret = uke_flicker_init(flicker->state, bytes, calibration->sample_rate_millihz,
			      calibration->minimum_modulation_ppm, calibration->saturation);
	if (ret <= 0) {
		if (!ret)
			ret = -ENODATA;
		goto free_state;
	}
	flicker->queue = uke_camera_flicker_queue_alloc(supplier, uke_flicker_receive, flicker);
	if (IS_ERR(flicker->queue)) {
		ret = PTR_ERR(flicker->queue);
		goto free_state;
	}
	flicker->client.controller = flicker;
	flicker->client.ops = &uke_camera_flicker_client_ops;
	return flicker;

free_state:
	kfree(flicker->state);
free_controller:
	kfree(flicker);
	return ERR_PTR(ret);
}

static int uke_camera_flicker_attach(struct uke_camera_flicker *flicker, u32 route,
			      const struct uke_camera_flicker_sensor *sensor)
{
	int ret = 0;

	if (route > UKE_FLICKER_REAR || !sensor || !sensor->control_lock || !sensor->set_frequency)
		return -EINVAL;
	mutex_lock(&flicker->lock);
	if (flicker->sensors[route].control_lock)
		ret = -EBUSY;
	else
		flicker->sensors[route] = *sensor;
	mutex_unlock(&flicker->lock);
	return ret;
}

static int uke_camera_flicker_control(struct uke_camera_flicker *flicker, u32 route,
				      u32 value, bool stream)
{
	struct uke_camera_flicker_call call = {
		.flicker = flicker, .locked_route = route, .pending_exposure = !stream,
	};
	const struct uke_flicker_ops ops = uke_flicker_operations(&call);
	int ret = -ENODEV;

	if (route > UKE_FLICKER_REAR)
		return -EINVAL;
	mutex_lock(&flicker->lock);
	if (flicker->sensors[route].control_lock) {
		lockdep_assert_held(flicker->sensors[route].control_lock);
		/* A queue reset may still be waiting for the worker. */
		if (!uke_camera_flicker_queue_current(flicker->queue, flicker->sample_epoch))
			uke_flicker_discontinuity(flicker->state);
		else
			uke_flicker_expire(flicker->state, ktime_get_boottime_ns());
		if (stream)
			ret = uke_flicker_stream(flicker->state, &ops, route, value);
		else
			ret = uke_flicker_policy(flicker->state, &ops, route, value);
	}
	mutex_unlock(&flicker->lock);
	return ret;
}

static int uke_camera_flicker_set_policy(struct uke_camera_flicker *flicker, u32 route, u32 mode)
{
	return uke_camera_flicker_control(flicker, route, mode, false);
}

static int uke_camera_flicker_set_stream(struct uke_camera_flicker *flicker, u32 route, bool active)
{
	return uke_camera_flicker_control(flicker, route, active, true);
}

static void uke_camera_flicker_detach(struct uke_camera_flicker *flicker, u32 route)
{
	struct uke_camera_flicker_call call = { .flicker = flicker, .locked_route = route };
	const struct uke_flicker_ops ops = uke_flicker_operations(&call);

	if (route > UKE_FLICKER_REAR)
		return;
	mutex_lock(&flicker->lock);
	if (flicker->sensors[route].control_lock) {
		lockdep_assert_held(flicker->sensors[route].control_lock);
		uke_flicker_stream(flicker->state, &ops, route, 0);
		uke_flicker_policy(flicker->state, &ops, route, V4L2_CID_POWER_LINE_FREQUENCY_DISABLED);
		flicker->sensors[route] = (struct uke_camera_flicker_sensor){};
	}
	mutex_unlock(&flicker->lock);
}

static void uke_camera_flicker_free(struct uke_camera_flicker *flicker)
{
	uke_camera_flicker_queue_free(flicker->queue);
	kfree(flicker->state);
	kfree(flicker);
}

static const struct uke_camera_flicker_client_ops uke_camera_flicker_client_ops = {
	.attach = uke_camera_flicker_attach,
	.set_policy = uke_camera_flicker_set_policy,
	.set_stream = uke_camera_flicker_set_stream,
	.detach = uke_camera_flicker_detach,
};

#ifdef __KERNEL__
static int uke_camera_flicker_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct uke_camera_flicker_calibration calibration;
	struct uke_camera_flicker *flicker;
	struct device_node *node;
	struct device *supplier;
	u32 values[3];
	int ret;

	if (of_property_count_u32_elems(dev->of_node, "xiaomi,optical-calibration") != ARRAY_SIZE(values))
		return -EINVAL;
	ret = of_property_read_u32_array(dev->of_node, "xiaomi,optical-calibration", values, ARRAY_SIZE(values));
	if (ret || values[2] > S32_MAX)
		return -EINVAL;
	calibration = (struct uke_camera_flicker_calibration){ values[0], values[1], values[2] };
	node = of_parse_phandle(dev->of_node, "xiaomi,ssc", 0);
	if (!node)
		return -EINVAL;
	supplier = uke_ssc_flicker_link(dev, node);
	of_node_put(node);
	if (IS_ERR(supplier))
		return dev_err_probe(dev, PTR_ERR(supplier), "Failed to link SSC flicker supplier\n");
	flicker = uke_camera_flicker_alloc(supplier, &calibration);
	put_device(supplier);
	if (IS_ERR(flicker))
		return dev_err_probe(dev, PTR_ERR(flicker), "Failed to initialize calibrated flicker\n");
	platform_set_drvdata(pdev, &flicker->client);
	return 0;
}

static void uke_camera_flicker_remove(struct platform_device *pdev)
{
	struct uke_camera_flicker_client *client = platform_get_drvdata(pdev);

	uke_camera_flicker_free(client->controller);
}

static const struct of_device_id uke_camera_flicker_match[] = {
	{ .compatible = "xiaomi,uke-camera-flicker" },
	{ }
};
MODULE_DEVICE_TABLE(of, uke_camera_flicker_match);

static struct platform_driver uke_camera_flicker_driver = {
	.probe = uke_camera_flicker_probe,
	.remove = uke_camera_flicker_remove,
	.driver = {
		.name = UKE_CAMERA_FLICKER_DRIVER_NAME,
		.of_match_table = uke_camera_flicker_match,
	},
};
module_platform_driver(uke_camera_flicker_driver);
MODULE_DESCRIPTION("Uke SSC light flicker detection for camera exposure control");
MODULE_LICENSE("GPL");
#endif
