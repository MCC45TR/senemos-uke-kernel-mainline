#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
tree=$(realpath -e -- "${1:?Provide a patched kernel source tree}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
connector=$tree/drivers/gpu/drm/drm_connector.c
resources=$tree/drivers/gpu/drm/drm_mode_config.c
topology=$tree/drivers/gpu/drm/display/drm_dp_mst_topology.c

cat > "$work/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define READ_ONCE(value) (value)
#define WRITE_ONCE(value, data) ((value) = (data))
#define EXPORT_SYMBOL(name)
#define mutex_lock(object) ((void)(object))
#define mutex_unlock(object) ((void)(object))
#define list_del_init(object) ((void)(object))
#define drm_privacy_screen_unregister_notifier(screen, notifier) ((void)(screen), (void)(notifier))
#define drm_sysfs_connector_remove_early(connector) ((void)(connector))
#define drm_debugfs_connector_remove(connector) ((void)(connector))
#define drm_sysfs_connector_remove(connector) ((void)(connector))

enum { DRM_CONNECTOR_INITIALIZING, DRM_CONNECTOR_REGISTERED,
       DRM_CONNECTOR_UNREGISTERED };
struct drm_connector;
struct connector_funcs {
	void (*early_unregister)(struct drm_connector *);
};
struct drm_connector {
	int registration_state, mutex, global_connector_list_entry;
	bool batched_removal, privacy_screen;
	int privacy_screen_notifier;
	const struct connector_funcs *funcs;
};
static int connector_list_lock;
C

sed -n '/^drm_connector_unregister_internal(/,/^EXPORT_SYMBOL(drm_connector_unregister_for_hotplug);/p' "$connector" > "$work/unregister"
grep -q '^EXPORT_SYMBOL(drm_connector_unregister_for_hotplug);$' "$work/unregister"
printf 'static void\n' >> "$work/test.c"
cat "$work/unregister" >> "$work/test.c"

printf '\nstatic bool listed(struct drm_connector *connector)\n{\n\tdo {\n' >> "$work/test.c"
sed -n '/^[[:space:]]*if (READ_ONCE(connector->batched_removal))$/,+1p' "$resources" >> "$work/test.c"
printf '\t\treturn true;\n\t} while (0);\n\treturn false;\n}\n' >> "$work/test.c"
printf '\nstatic int getconnector(struct drm_connector *connector)\n{\n\tint ret = 0;\n' >> "$work/test.c"
sed -n '/^\s*connector = drm_connector_lookup(dev, file_priv, out_resp->connector_id);$/,+6p' "$connector" |
    tail -n +2 >> "$work/test.c"
printf 'out:\n\treturn ret;\n}\n' >> "$work/test.c"
printf '\nstatic bool cleanup(struct drm_connector *connector)\n{\n' >> "$work/test.c"
sed -n '/^\s*bool send_hotplug = .*batched_removal/p' "$connector" >> "$work/test.c"
grep -Fq 'if (dev->registered && send_hotplug)' "$connector"
printf '\tmemset(connector, 0, sizeof(*connector));\n\treturn send_hotplug;\n}\n' >> "$work/test.c"

cat >> "$work/test.c" <<'C'
static const struct connector_funcs funcs;

int main(void)
{
	struct drm_connector first = { .registration_state = DRM_CONNECTOR_REGISTERED,
				       .funcs = &funcs };
	struct drm_connector second = first, other = first;
	struct drm_connector unregistered = { .funcs = &funcs };

	assert(listed(&first) && getconnector(&first) == 0);
	drm_connector_unregister_for_hotplug(&first);
	drm_connector_unregister_for_hotplug(&second);
	assert(first.registration_state == DRM_CONNECTOR_UNREGISTERED);
	assert(!listed(&first) && !listed(&second));
	assert(getconnector(&first) == -ENOENT);
	assert(!cleanup(&second) && !cleanup(&first));
	assert(listed(&other) && getconnector(&other) == 0);
	drm_connector_unregister(&other);
	assert(other.registration_state == DRM_CONNECTOR_UNREGISTERED);
	assert(listed(&other) && cleanup(&other));
	drm_connector_unregister_for_hotplug(&unregistered);
	assert(cleanup(&unregistered));
	return 0;
}
C

# The topology owns the notification and unpublishes before dropping its ref.
awk '
/^drm_dp_delayed_destroy_port\(/ { port = 1 }
/^static void drm_dp_delayed_destroy_work\(/ { work = 1 }
port && /drm_connector_unregister_for_hotplug\(port->connector\)/ { unregister = NR }
port && /drm_connector_put\(port->connector\)/ { put = NR }
port && /^}/ { port = 0 }
work && /drm_dp_delayed_destroy_port\(port\)/ { destroy = NR }
work && /drm_kms_helper_hotplug_event\(mgr->dev\)/ { event = NR; count++ }
work && /^}/ { work = 0 }
END { exit !(unregister && unregister < put && destroy && destroy < event && count == 1) }
' "$topology"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror "${work}/test.c" -o "$work/test"
"$work/test"
printf '%s\n' 'MST removal notification: both ports hidden before batch event, no tail event, regular cleanup preserved'
