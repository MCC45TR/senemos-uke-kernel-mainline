// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define BIT(n) (1U << (n))
#define container_of(pointer, type, member) \
	((type *)((char *)(pointer) - offsetof(type, member)))

enum drm_connector_status {
	connector_status_unknown,
	connector_status_connected,
	connector_status_disconnected,
};

enum drm_connector_dp_event {
	DRM_CONNECTOR_NO_EXTRA_STATUS,
	DRM_CONNECTOR_DP_IRQ_HPD,
};

struct work_struct {
	int unused;
};

struct drm_device {
	struct {
		bool mutex;
	} mode_config;
};

struct drm_connector {
	struct drm_device *dev;
	enum drm_connector_status status;
	unsigned int notifications;
};

struct drm_bridge;
struct drm_bridge_funcs {
	enum drm_connector_status (*detect)(struct drm_bridge *, struct drm_connector *);
};

struct drm_bridge {
	const struct drm_bridge_funcs *funcs;
	enum drm_connector_status detected;
	int next_event;
};

struct drm_bridge_connector {
	struct drm_connector base;
	struct drm_bridge *bridge_detect;
	int hpd_probe_pending;
	struct work_struct hpd_probe_work;
};

static void mutex_lock(bool *locked)
{
	assert(!*locked);
	*locked = true;
}

static void mutex_unlock(bool *locked)
{
	assert(*locked);
	*locked = false;
}

#define atomic_read(pending) (*(pending))

static int atomic_xchg(int *pending, int replacement)
{
	int value = *pending;

	*pending = replacement;
	return value;
}

static void drm_kms_helper_connector_hotplug_event(struct drm_connector *connector)
{
	assert(!connector->dev->mode_config.mutex);
	connector->notifications++;
}

static void drm_bridge_connector_hpd_notify(struct drm_connector *connector,
					   enum drm_connector_status status,
					   enum drm_connector_dp_event event)
{
	(void)connector;
	(void)status;
	(void)event;
}

#include "probe.inc"

static enum drm_connector_status detect(struct drm_bridge *bridge, struct drm_connector *connector)
{
	struct drm_bridge_connector *owner =
		container_of(connector, struct drm_bridge_connector, base);

	assert(connector->dev->mode_config.mutex);
	owner->hpd_probe_pending |= bridge->next_event;
	bridge->next_event = 0;
	return bridge->detected;
}

static void exercise_superseded_level(enum drm_connector_status initial,
				      enum drm_connector_status superseded)
{
	const struct drm_bridge_funcs funcs = { .detect = detect };
	struct drm_device device = {};
	struct drm_bridge bridge = {
		.funcs = &funcs,
		.detected = superseded,
		.next_event = HPD_PROBE_PENDING | HPD_PROBE_LEVEL,
	};
	struct drm_bridge_connector connector = {
		.base = { .dev = &device, .status = initial },
		.bridge_detect = &bridge,
		.hpd_probe_pending = HPD_PROBE_PENDING | HPD_PROBE_LEVEL,
	};

	drm_bridge_connector_hpd_probe_work(&connector.hpd_probe_work);
	assert(connector.base.status == initial);
	assert(connector.base.notifications == 0);
	assert(!device.mode_config.mutex);

	bridge.detected = initial;
	drm_bridge_connector_hpd_probe_work(&connector.hpd_probe_work);
	assert(connector.base.status == initial);
	assert(connector.base.notifications == 1);
	assert(connector.hpd_probe_pending == 0);
}

static void exercise_irq_and_synchronous_notification(void)
{
	const struct drm_bridge_funcs funcs = { .detect = detect };
	struct drm_device device = {};
	struct drm_bridge bridge = {
		.funcs = &funcs,
		.detected = connector_status_connected,
		.next_event = HPD_PROBE_PENDING,
	};
	struct drm_bridge_connector connector = {
		.base = { .dev = &device, .status = connector_status_disconnected },
		.bridge_detect = &bridge,
		.hpd_probe_pending = HPD_PROBE_PENDING,
	};

	drm_bridge_connector_hpd_probe_work(&connector.hpd_probe_work);
	assert(connector.base.status == connector_status_connected);
	assert(connector.base.notifications == 1);
	drm_bridge_connector_hpd_probe_work(&connector.hpd_probe_work);
	assert(connector.base.notifications == 1);

	connector.hpd_probe_pending = HPD_PROBE_PENDING | HPD_PROBE_LEVEL;
	drm_bridge_connector_handle_hpd(&connector, connector_status_connected,
				       DRM_CONNECTOR_NO_EXTRA_STATUS);
	assert(connector.base.status == connector_status_connected);
	assert(connector.base.notifications == 2);
}

int main(void)
{
	exercise_superseded_level(connector_status_connected, connector_status_disconnected);
	exercise_superseded_level(connector_status_disconnected, connector_status_connected);
	exercise_irq_and_synchronous_notification();
	puts("Deferred HPD publication, IRQ delivery and synchronous notification passed.");
	return 0;
}
