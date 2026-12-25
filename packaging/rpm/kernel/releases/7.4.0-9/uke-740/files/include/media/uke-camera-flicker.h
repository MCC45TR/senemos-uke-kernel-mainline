/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MEDIA_UKE_CAMERA_FLICKER_H
#define _MEDIA_UKE_CAMERA_FLICKER_H

#include <linux/types.h>
#ifdef __KERNEL__
#include <linux/device.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/string.h>
#endif

struct device;
struct mutex;
struct uke_camera_flicker;

enum uke_flicker_camera {
	UKE_FLICKER_FRONT = 0,
	UKE_FLICKER_REAR = 1,
};

struct uke_camera_flicker_calibration {
	u32 sample_rate_millihz;
	u32 minimum_modulation_ppm;
	s32 saturation;
};

struct uke_camera_flicker_sensor {
	struct mutex *control_lock;
	void *context;
	/* Called with control_lock held. Use the existing exposure setter. */
	int (*set_frequency)(void *context, u32 optical_hz, bool pending_exposure);
};

struct uke_camera_flicker_client_ops {
	int (*attach)(struct uke_camera_flicker *controller, u32 route,
		      const struct uke_camera_flicker_sensor *sensor);
	/* The route's control_lock is held for these three calls. */
	int (*set_policy)(struct uke_camera_flicker *controller, u32 route, u32 mode);
	int (*set_stream)(struct uke_camera_flicker *controller, u32 route, bool active);
	void (*detach)(struct uke_camera_flicker *controller, u32 route);
};

struct uke_camera_flicker_client {
	struct uke_camera_flicker *controller;
	const struct uke_camera_flicker_client_ops *ops;
};

#ifdef __KERNEL__
#define UKE_CAMERA_FLICKER_DRIVER_NAME "uke-camera-flicker"

/* The managed device link keeps the supplier bound through sensor teardown. */
static inline struct uke_camera_flicker_client *uke_camera_flicker_get(struct device *consumer)
{
	struct uke_camera_flicker_client *client;
	struct device_node *node;
	struct platform_device *pdev;

	if (!of_property_present(consumer->of_node, "xiaomi,flicker-controller"))
		return NULL;
	node = of_parse_phandle(consumer->of_node, "xiaomi,flicker-controller", 0);
	if (!node)
		return ERR_PTR(-EINVAL);
	if (!of_device_is_compatible(node, "xiaomi,uke-camera-flicker")) {
		of_node_put(node);
		return ERR_PTR(-EINVAL);
	}
	if (!of_device_is_available(node)) {
		of_node_put(node);
		return NULL;
	}
	pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!pdev)
		return ERR_PTR(-EPROBE_DEFER);

	device_lock(&pdev->dev);
	if (!device_is_bound(&pdev->dev))
		client = ERR_PTR(-EPROBE_DEFER);
	else if (strcmp(pdev->dev.driver->name, UKE_CAMERA_FLICKER_DRIVER_NAME))
		client = ERR_PTR(-ENODEV);
	else if (!device_link_add(consumer, &pdev->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
		client = ERR_PTR(-ENOMEM);
	else
		client = platform_get_drvdata(pdev);
	device_unlock(&pdev->dev);
	put_device(&pdev->dev);
	return client;
}
#endif

#endif
