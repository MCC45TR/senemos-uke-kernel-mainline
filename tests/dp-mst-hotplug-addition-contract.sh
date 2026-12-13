#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
tree=$(realpath -e -- "${1:?Provide a patched kernel source tree}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
connector=$tree/drivers/gpu/drm/drm_connector.c
topology=$tree/drivers/gpu/drm/display/drm_dp_mst_topology.c
msm=$tree/drivers/gpu/drm/msm/dp/dp_mst_drm.c

cat > "$work/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

#define READ_ONCE(value) (value)
#define EXPORT_SYMBOL(name)
#define WARN_ON(condition) (condition)
#define mutex_lock(object) ((void)(object))
#define mutex_unlock(object) ((void)(object))
#define lockdep_assert_held(object) ((void)(object))
#define list_add_tail(entry, head) ((void)(entry), (void)(head))
#define drm_debugfs_connector_add(connector) ((void)(connector))
#define drm_debugfs_connector_remove(connector) ((void)(connector))
#define drm_sysfs_connector_remove(connector) ((void)(connector))
#define drm_privacy_screen_register_notifier(screen, notifier) ((void)(screen), (void)(notifier))
#define drm_mode_object_register(dev, base) ((void)(dev), (void)(base))
#define drm_connector_add(connector) ((void)(connector))
#define drm_sysfs_connector_add_late(connector) ((void)(connector), late_error)
#define DP_PEER_DEVICE_NONE 0

enum { DRM_CONNECTOR_INITIALIZING, DRM_CONNECTOR_REGISTERED };
struct drm_connector;
struct connector_funcs {
	void (*destroy)(struct drm_connector *);
	int (*late_register)(struct drm_connector *);
	void (*early_unregister)(struct drm_connector *);
};
struct drm_device {
	bool registered;
};
struct drm_connector {
	struct drm_device *dev;
	const struct connector_funcs *funcs;
	int mutex, base, registration_state, global_connector_list_entry;
	int privacy_screen_notifier;
	bool privacy_screen;
};
static int connector_list_lock, connector_list;
static int port_events, card_events, late_error;

static int drm_sysfs_connector_add(struct drm_connector *connector)
{
	(void)connector;
	return 0;
}

static void drm_sysfs_connector_hotplug_event(struct drm_connector *connector)
{
	assert(connector->registration_state == DRM_CONNECTOR_REGISTERED);
	port_events++;
}
C
printf 'static int\n' >> "$work/test.c"
sed -n '/^drm_connector_register_internal(/,/^EXPORT_SYMBOL(drm_connector_dynamic_register_for_hotplug);/p' "$connector" >> "$work/test.c"

cat >> "$work/test.c" <<'C'
struct drm_dp_mst_branch { int stub; };
struct drm_dp_mst_port;
struct drm_dp_mst_topology_mgr;
struct topology_cbs {
	struct drm_connector *(*add_connector)(struct drm_dp_mst_topology_mgr *, struct drm_dp_mst_port *, const char *);
	bool batch_connector_registration;
};
struct drm_dp_mst_port {
	struct drm_dp_mst_topology_mgr *mgr;
	struct drm_connector *connector;
	int port_num, pdt, mcs, cached_edid;
	struct { int ddc; } aux;
};
struct drm_dp_mst_topology_mgr {
	struct drm_device *dev;
	const struct topology_cbs *cbs;
	int probe_lock;
	bool connector_registered;
};
#define build_mst_prop_path(mstb, port, path, size) ((void)(mstb), (void)(port), (void)(size), (path)[0] = 0)
#define drm_dp_mst_is_end_device(pdt, mcs) ((void)(pdt), (void)(mcs), false)
#define drm_dp_mst_port_is_logical(port) ((void)(port), false)
#define drm_edid_read_ddc(connector, ddc) ((void)(connector), (void)(ddc), 0)
#define drm_err(dev, message, port, ret) ((void)(dev), (void)(message), (void)(port), (void)(ret))
#define drm_kms_helper_hotplug_event(dev) ((void)(dev), card_events++)
C
printf 'static void\n' >> "$work/test.c"
sed -n '/^drm_dp_mst_port_add_connector(/,/^}/p' "$topology" >> "$work/test.c"

printf 'static void done(struct drm_dp_mst_topology_mgr *mgr, int ret)\n{\n\tstruct drm_device *dev = mgr->dev;\n\tbool send_hotplug;\n' >> "$work/test.c"
sed -n '/^[[:space:]]*send_hotplug = ret > 0 || mgr->connector_registered;$/,/^[[:space:]]*drm_kms_helper_hotplug_event(dev);$/p' "$topology" >> "$work/test.c"
printf '}\n' >> "$work/test.c"
awk '
/^static void drm_dp_mst_up_req_work\(/ { work=1 }
work && /send_hotplug \|= mgr->connector_registered/ { acc=NR }
work && /mgr->connector_registered = false/ { clear=NR }
work && /mutex_unlock\(&mgr->probe_lock\)/ { unlock=NR }
work && /drm_kms_helper_hotplug_event\(mgr->dev\)/ { notify=NR }
work && /^}/ { work=0 }
END { exit !(acc && acc<clear && clear<unlock && unlock<notify) }
' "$topology"
grep -Fq '.batch_connector_registration = true,' "$msm"

cat >> "$work/test.c" <<'C'
static void destroy(struct drm_connector *connector) { (void)connector; }
static const struct connector_funcs funcs = { .destroy = destroy };
static struct drm_connector connectors[2];

static struct drm_connector *
add(struct drm_dp_mst_topology_mgr *mgr, struct drm_dp_mst_port *port, const char *path)
{
	(void)path;
	connectors[port->port_num] = (struct drm_connector){ .dev=mgr->dev, .funcs=&funcs };
	return &connectors[port->port_num];
}

int main(void)
{
	struct drm_device dev = { .registered=true };
	struct topology_cbs cbs = { .add_connector=add };
	struct drm_dp_mst_topology_mgr mgr = { .dev=&dev, .cbs=&cbs };
	struct drm_dp_mst_port p0 = { .mgr=&mgr, .port_num=0 };
	struct drm_dp_mst_port p1 = { .mgr=&mgr, .port_num=1 };
	struct drm_dp_mst_branch branch;

	drm_dp_mst_port_add_connector(&branch, &p0);
	assert(port_events==1 && !mgr.connector_registered);
	done(&mgr, 1);
	assert(card_events==1);

	cbs.batch_connector_registration=true;
	drm_dp_mst_port_add_connector(&branch, &p0);
	drm_dp_mst_port_add_connector(&branch, &p1);
	assert(port_events==1 && mgr.connector_registered);
	assert(p0.connector->registration_state==DRM_CONNECTOR_REGISTERED);
	assert(p1.connector->registration_state==DRM_CONNECTOR_REGISTERED);
	done(&mgr, 1);
	assert(card_events==2 && !mgr.connector_registered);

	drm_dp_mst_port_add_connector(&branch, &p0);
	late_error = -EIO;
	drm_dp_mst_port_add_connector(&branch, &p1);
	assert(p1.connector->registration_state==DRM_CONNECTOR_INITIALIZING);
	done(&mgr, -EIO);
	assert(card_events==3 && !mgr.connector_registered);
	drm_dp_mst_port_add_connector(&branch, &p0);
	done(&mgr, -EIO);
	assert(card_events==3 && port_events==1);
	return 0;
}
C
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror "$work/test.c" -o "$work/test"
"$work/test"
printf '%s\n' 'MST discovery: one batch event after both ports, partial success published, legacy events retained'
