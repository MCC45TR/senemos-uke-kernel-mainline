/* SPDX-License-Identifier: GPL-2.0-only */
/* Included by MSM DSI after bridge connector creation. KWin remains master. */
#include <linux/delay.h>
#include <linux/miscdevice.h>
#include <linux/of.h>
#include <linux/pid.h>
#include <linux/unaligned.h>
#include <linux/uaccess.h>
#include <drm/drm_crtc.h>
#include <drm/drm_drv.h>
#include <drm/drm_managed.h>
#include <drm/drm_probe_helper.h>
#include "uke_panel_policy.h"

struct uke_panel {
	struct miscdevice misc;
	struct drm_connector *dsi;
	struct pid *owner;
	atomic_t claimed;
	struct mutex lock;
	enum uke_panel_state state;
};

static bool uke_panel_has_desktop(struct drm_device *dev)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *c;
	bool ready = false;

	drm_connector_list_iter_begin(dev, &iter);
	drm_for_each_connector_iter(c, &iter) {
		if (c->connector_type == DRM_MODE_CONNECTOR_DisplayPort &&
		    c->status == connector_status_connected && c->state &&
		    c->state->crtc && c->state->crtc->state &&
		    c->state->crtc->state->active && !c->display_info.non_desktop) {
			ready = true;
			break;
		}
	}
	drm_connector_list_iter_end(&iter);
	return ready;
}

static int uke_panel_switch(struct uke_panel *panel, enum uke_panel_state next)
{
	struct drm_connector *c = panel->dsi;
	struct drm_device *dev = c->dev;
	struct msm_drm_private *priv = dev->dev_private;
	struct drm_modeset_acquire_ctx ctx;
	bool offline = next == UKE_WITHDRAWN || next == UKE_RETURNING;
	bool offered = next == UKE_OFFERED;
	int idx, ret;

	lockdep_assert_held(&panel->lock);
	if (!drm_dev_enter(dev, &idx))
		return -ENODEV;

	/* Same ordering as connector probing. Never notify while locked. */
	mutex_lock(&dev->mode_config.mutex);
	DRM_MODESET_LOCK_ALL_BEGIN(dev, ctx, 0, ret);
	if (!dev->registered || !priv || !c->state) {
		ret = -ENODEV;
		goto done;
	}
	ret = uke_panel_transition(panel->state, next, uke_panel_has_desktop(dev),
				   !!c->state->crtc, !!c->force);
	if (ret)
		goto done;
	if (next == UKE_WITHDRAWN && (c->display_info.non_desktop ||
				      c->status != connector_status_connected)) {
		ret = -EBUSY;
		goto done;
	}
	ret = drm_object_property_set_value(&c->base,
			dev->mode_config.non_desktop_property, offered);
	if (ret)
		goto done;
	c->display_info.non_desktop = offered;
	c->force = offline ? DRM_FORCE_OFF : 0;
	c->status = offline ? connector_status_disconnected : connector_status_connected;
	c->epoch_counter++;
	/* Serialized with atomic connector updates by connection_mutex. */
	priv->uke_panel_owner = next == UKE_DESKTOP ? NULL : panel->owner;
	WRITE_ONCE(panel->state, next);
done:
	DRM_MODESET_LOCK_ALL_END(dev, ctx, ret);
	mutex_unlock(&dev->mode_config.mutex);
	if (!ret)
		drm_kms_helper_hotplug_event(dev);
	drm_dev_exit(idx);
	return ret;
}

static int uke_panel_open(struct inode *inode, struct file *file)
{
	struct uke_panel *p = container_of(file->private_data, struct uke_panel, misc);

	if (atomic_cmpxchg(&p->claimed, 0, 1))
		return -EBUSY;
	/* misc_open serializes against the final managed deregistration. */
	if (!kref_get_unless_zero(&p->dsi->dev->ref)) {
		atomic_set(&p->claimed, 0);
		return -ENODEV;
	}
	file->private_data = p;
	return nonseekable_open(inode, file);
}

static ssize_t uke_panel_write(struct file *file, const char __user *buf,
			       size_t count, loff_t *pos)
{
	struct uke_panel *p = file->private_data;
	enum uke_panel_state next;
	u8 command[5];
	struct pid *owner = NULL;
	int ret;

	if (count != 1 && count != sizeof(command))
		return -EINVAL;
	if (copy_from_user(command, buf, count))
		return -EFAULT;
	if ((command[0] == 'W') != (count == sizeof(command)))
		return -EINVAL;
	switch (command[0]) {
	case 'W':
		owner = find_get_pid(get_unaligned_le32(command + 1));
		if (!owner)
			return -ESRCH;
		next = UKE_WITHDRAWN;
		break;
	case 'L':
		next = UKE_OFFERED;
		break;
	case 'R':
		next = UKE_RETURNING;
		break;
	default:
		return -EINVAL;
	}
	mutex_lock(&p->lock);
	if (owner && p->owner) {
		put_pid(owner);
		ret = -EBUSY;
	} else {
		if (owner)
			p->owner = owner;
		ret = uke_panel_switch(p, next);
		if (ret && owner) {
			put_pid(p->owner);
			p->owner = NULL;
		}
	}
	mutex_unlock(&p->lock);
	return ret ? ret : (ssize_t)count;
}

static int uke_panel_close(struct inode *inode, struct file *file)
{
	struct uke_panel *p = file->private_data;

	mutex_lock(&p->lock);
	/* A lost broker has no Wayland client left to acknowledge withdrawal. */
	if (p->state == UKE_OFFERED && !uke_panel_switch(p, UKE_RETURNING))
		msleep(350);
	if (p->state != UKE_DESKTOP)
		uke_panel_switch(p, UKE_DESKTOP);
	put_pid(p->owner);
	p->owner = NULL;
	mutex_unlock(&p->lock);
	atomic_set(&p->claimed, 0);
	drm_dev_put(p->dsi->dev);
	return 0;
}

static const struct file_operations uke_panel_fops = {
	.owner = THIS_MODULE,
	.open = uke_panel_open,
	.write = uke_panel_write,
	.release = uke_panel_close,
};

static bool uke_panel_scanout(struct uke_panel *p)
{
	struct drm_connector *c = p->dsi;
	struct drm_device *dev = c->dev;
	struct drm_modeset_acquire_ctx ctx;
	bool active = false;
	int idx, ret;

	if (!drm_dev_enter(dev, &idx))
		return false;
	DRM_MODESET_LOCK_ALL_BEGIN(dev, ctx, 0, ret);
	active = READ_ONCE(p->state) == UKE_OFFERED &&
		 c->state && c->state->crtc && c->state->crtc->state &&
		 c->state->crtc->state->active && uke_panel_has_desktop(dev);
	DRM_MODESET_LOCK_ALL_END(dev, ctx, ret);
	drm_dev_exit(idx);
	return !ret && active;
}

static ssize_t role_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct miscdevice *misc = dev_get_drvdata(dev);
	struct uke_panel *p = container_of(misc, struct uke_panel, misc);
	static const char * const roles[] = {
		"desktop", "withdrawn", "offered", "returning",
	};

	if (READ_ONCE(p->state) == UKE_OFFERED && uke_panel_scanout(p))
		return sysfs_emit(buf, "scanout\n");
	return sysfs_emit(buf, "%s\n", roles[READ_ONCE(p->state)]);
}
static DEVICE_ATTR_RO(role);

static int uke_panel_vrr(struct device *dev, unsigned int *hz,
			 unsigned int *upper, unsigned int requested)
{
	struct miscdevice *misc = dev_get_drvdata(dev);
	struct uke_panel *p = container_of(misc, struct uke_panel, misc);
	struct drm_device *drm = p->dsi->dev;
	struct msm_drm_private *priv = drm->dev_private;
	struct drm_modeset_acquire_ctx ctx;
	int idx, ret;

	if (!drm_dev_enter(drm, &idx))
		return -ENODEV;

	mutex_lock(&p->lock);
	DRM_MODESET_LOCK_ALL_BEGIN(drm, ctx, 0, ret);
	if (!drm->registered || !priv || !priv->kms ||
	    !priv->kms->funcs->uke_vrr_floor)
		ret = -ENODEV;
	else if (p->state != UKE_DESKTOP || p->dsi->force ||
		 p->dsi->status != connector_status_connected ||
		 !p->dsi->state || !p->dsi->state->crtc ||
		 !p->dsi->state->best_encoder)
		ret = -EBUSY;
	else
		ret = priv->kms->funcs->uke_vrr_floor(p->dsi, &ctx, hz,
						     upper, requested);
	DRM_MODESET_LOCK_ALL_END(drm, ctx, ret);
	mutex_unlock(&p->lock);
	drm_dev_exit(idx);
	return ret;
}

static ssize_t vrr_floor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	unsigned int hz = 0, upper;
	int ret = uke_panel_vrr(dev, &hz, &upper, 0);

	if (ret)
		return ret;
	return sysfs_emit(buf, "%u %u\n", hz, upper);
}

static ssize_t vrr_floor_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	unsigned int hz, requested, upper;
	char pair[9], *second;
	int ret;

	if (!count || count >= sizeof(pair) || memchr(buf, 0, count))
		return -EINVAL;
	memcpy(pair, buf, count);
	pair[count] = 0;
	second = strchr(pair, ' ');
	if (!second)
		return -EINVAL;
	*second++ = 0;
	if (kstrtouint(pair, 10, &hz) || kstrtouint(second, 10, &requested) ||
	    !requested)
		return -EINVAL;
	ret = uke_panel_vrr(dev, &hz, &upper, requested);
	return ret ? ret : (ssize_t)count;
}
static DEVICE_ATTR_RW(vrr_floor);

static struct attribute *uke_panel_attrs[] = {
	&dev_attr_role.attr,
	&dev_attr_vrr_floor.attr,
	NULL,
};
ATTRIBUTE_GROUPS(uke_panel);

static void uke_panel_remove(struct drm_device *dev, void *data)
{
	struct uke_panel *p = data;

	misc_deregister(&p->misc);
}

static void uke_panel_register(struct drm_connector *c)
{
	struct drm_device *dev = c->dev;
	struct uke_panel *p;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    c->connector_type != DRM_MODE_CONNECTOR_DSI ||
	    !drm_drv_uses_atomic_modeset(dev))
		return;
	p = drmm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return;
	p->dsi = c;
	mutex_init(&p->lock);
	p->misc.minor = MISC_DYNAMIC_MINOR;
	p->misc.name = "uke-keyboard-panel";
	p->misc.parent = dev->dev;
	p->misc.mode = 0600;
	p->misc.fops = &uke_panel_fops;
	p->misc.groups = uke_panel_groups;
	if (misc_register(&p->misc))
		return;
	if (drmm_add_action_or_reset(dev, uke_panel_remove, p))
		dev_warn(dev->dev, "cannot register keyboard panel control\n");
}
