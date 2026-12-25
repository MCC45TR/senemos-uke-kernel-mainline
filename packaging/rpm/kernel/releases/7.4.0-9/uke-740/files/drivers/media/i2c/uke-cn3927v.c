// SPDX-License-Identifier: GPL-2.0-only
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/list.h>
#include <linux/limits.h>
#include <linux/module.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <media/v4l2-async.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>

#include "cn3927v-transport.h"

#define UKE_CN3927V_ADDRESS 0x0c
#define UKE_CN3927V_PARK_MIDDLE 0

enum cn3927v_focus_control {
	CN3927V_FOCUS_ABSOLUTE,
	CN3927V_FOCUS_RELATIVE,
	CN3927V_FOCUS_NUM_CONTROLS,
};

static const struct {
	const char *name;
	const char *phandle;
	const char *provider;
	unsigned int voltage_uv;
	unsigned int load_ua;
	unsigned int rise_us;
	unsigned int fall_us;
} cn3927v_supplies[] = {
	{ "vboost", "vboost-supply", "pmxr2230_bob", 3296000, 103000, 0, 0 },
	{ "vaf", "vaf-supply", "pmxr2230_l14", 2800000, 150000, 10000, 1000 },
	{ "vio", "vio-supply", "pmxr2230_l20", 1800000, 106000, 2000, 0 },
};

struct cn3927v_session {
	struct list_head entry;
	struct v4l2_fh *fh;
	bool has_focus_ref;
};

struct cn3927v {
	struct v4l2_subdev sd;
	struct v4l2_ctrl_handler ctrls;
	struct list_head sessions;
	struct v4l2_ctrl *focus[CN3927V_FOCUS_NUM_CONTROLS];
	int near_direction;
	struct regmap *map;
	struct regulator *supplies[ARRAY_SIZE(cn3927v_supplies)];
	unsigned long voltage_votes;
	unsigned long load_votes;
	unsigned long enabled;
	bool initialized;
	bool needs_park;
	bool position_known;
};

static const struct regmap_config cn3927v_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = CN3927V_ADVANCED_MODE,
	.cache_type = REGCACHE_NONE,
};

static struct cn3927v *cn3927v_from_dev(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);

	return container_of(sd, struct cn3927v, sd);
}

/* Keep the voltage and current votes scoped to this consumer. */
static int cn3927v_release_supply(struct cn3927v *lens, unsigned int i)
{
	struct regulator *supply = lens->supplies[i];
	int ret;

	if (lens->enabled & BIT(i)) {
		ret = regulator_disable(supply);
		if (ret)
			return ret;
		lens->enabled &= ~BIT(i);
		if (cn3927v_supplies[i].fall_us)
			fsleep(cn3927v_supplies[i].fall_us);
	}
	if (lens->load_votes & BIT(i)) {
		ret = regulator_set_load(supply, 0);
		if (ret)
			return ret;
		lens->load_votes &= ~BIT(i);
	}
	if (lens->voltage_votes & BIT(i)) {
		ret = regulator_set_voltage(supply, 0, INT_MAX);
		if (ret)
			return ret;
		lens->voltage_votes &= ~BIT(i);
	}
	return 0;
}

static int cn3927v_power_off(struct cn3927v *lens)
{
	int i, ret;

	lens->initialized = false;
	for (i = ARRAY_SIZE(cn3927v_supplies) - 1; i >= 0; i--) {
		ret = cn3927v_release_supply(lens, i);
		if (ret)
			return ret;
	}
	return 0;
}

static int cn3927v_enable_supply(struct cn3927v *lens, unsigned int i)
{
	struct regulator *supply = lens->supplies[i];
	unsigned int voltage = cn3927v_supplies[i].voltage_uv;
	int ret;

	if (lens->enabled & BIT(i))
		return 0;
	ret = regulator_set_voltage(supply, voltage, voltage);
	if (ret)
		return ret;
	lens->voltage_votes |= BIT(i);
	ret = regulator_set_load(supply, cn3927v_supplies[i].load_ua);
	if (ret)
		return ret;
	lens->load_votes |= BIT(i);
	ret = regulator_enable(supply);
	if (ret)
		return ret;
	lens->enabled |= BIT(i);
	if (cn3927v_supplies[i].rise_us)
		fsleep(cn3927v_supplies[i].rise_us);
	return 0;
}

static int cn3927v_runtime_resume(struct device *dev)
{
	struct cn3927v *lens = cn3927v_from_dev(dev);
	unsigned int i;
	int ret, cleanup;

	for (i = 0; i < ARRAY_SIZE(cn3927v_supplies); i++) {
		ret = cn3927v_enable_supply(lens, i);
		if (ret)
			goto rollback;
	}
	lens->position_known = false;
	ret = uke_cn3927v_initialize(lens->map);
	if (ret)
		goto rollback;
	lens->initialized = true;
	return 0;

rollback:
	cleanup = cn3927v_power_off(lens);
	if (cleanup)
		dev_err_ratelimited(dev, "lens supply rollback failed: %d\n", cleanup);
	return ret;
}

static int cn3927v_runtime_suspend(struct device *dev)
{
	struct cn3927v *lens = cn3927v_from_dev(dev);
	int ret;

	lens->position_known = false;
	if (lens->needs_park) {
		ret = uke_cn3927v_park(lens->map, UKE_CN3927V_PARK_MIDDLE);
		if (ret)
			return ret;
		lens->needs_park = false;
	}

	ret = cn3927v_power_off(lens);
	if (ret && cn3927v_runtime_resume(dev))
		dev_err_ratelimited(dev, "failed to restore lens supplies\n");
	return ret;
}

static int cn3927v_try_ctrl(struct v4l2_ctrl *ctrl)
{
	struct cn3927v *lens = container_of(ctrl->handler, struct cn3927v, ctrls);
	struct v4l2_ctrl *relative = lens->focus[CN3927V_FOCUS_RELATIVE];
	int position;

	if (!relative->is_new || !relative->val)
		return 0;
	if (ctrl->is_new)
		return -EINVAL;

	position = ctrl->cur.val + lens->near_direction * relative->val;
	ctrl->val = clamp_t(int, position, ctrl->minimum, ctrl->maximum);

	return 0;
}

/* Lens sessions are protected by the existing control handler mutex. */
static struct cn3927v_session *cn3927v_find_session(struct cn3927v *lens,
						    struct v4l2_fh *fh)
{
	struct cn3927v_session *session;

	lockdep_assert_held(lens->ctrls.lock);
	list_for_each_entry(session, &lens->sessions, entry)
		if (session->fh == fh)
			return session;

	return NULL;
}

static int cn3927v_set_ctrl_fh(struct v4l2_ctrl *ctrl, struct v4l2_fh *fh)
{
	struct cn3927v *lens = container_of(ctrl->handler, struct cn3927v, ctrls);
	struct v4l2_ctrl *relative = lens->focus[CN3927V_FOCUS_RELATIVE];
	struct cn3927v_session *session = fh ? cn3927v_find_session(lens, fh) : NULL;
	bool stepping = relative->is_new && !ctrl->is_new;
	struct device *dev = lens->sd.dev;
	int ret;

	if (ctrl->id != V4L2_CID_FOCUS_ABSOLUTE)
		return -EINVAL;

	if (stepping) {
		if (!relative->val)
			return 0;

		/* Relative focus needs a known position in the active session. */
		ret = pm_runtime_get_if_in_use(dev);
		if (ret <= 0)
			return ret ? ret : -EAGAIN;
		if (!lens->position_known) {
			ret = -EAGAIN;
			goto put;
		}
		/* A cached limit can outlive parking or a failed focus write. */
		if (ctrl->val == ctrl->cur.val) {
			ret = 0;
			goto put;
		}
	} else {
		ret = pm_runtime_resume_and_get(dev);
		if (ret < 0)
			return ret;
	}

	if (lens->initialized) {
		/* After an I2C error the actuator may have received the command. */
		lens->needs_park = true;
		ret = uke_cn3927v_set_position(lens->map, ctrl->val);
	} else {
		ret = -EIO;
	}
	lens->position_known = !ret;
	if (!ret && session && !session->has_focus_ref) {
		/* Transfer this command's reference to the issuing file. */
		session->has_focus_ref = true;
		return 0;
	}
put:
	pm_runtime_put(dev);

	return ret;
}

static int cn3927v_set_ctrl(struct v4l2_ctrl *ctrl)
{
	return cn3927v_set_ctrl_fh(ctrl, NULL);
}

static const struct v4l2_ctrl_ops cn3927v_ctrl_ops = {
	.try_ctrl = cn3927v_try_ctrl,
	.s_ctrl = cn3927v_set_ctrl,
	.s_ctrl_fh = cn3927v_set_ctrl_fh,
};

static int cn3927v_open(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct cn3927v *lens = container_of(sd, struct cn3927v, sd);
	struct cn3927v_session *session;

	session = kzalloc_obj(*session);
	if (!session)
		return -ENOMEM;
	session->fh = &fh->vfh;

	mutex_lock(lens->ctrls.lock);
	list_add(&session->entry, &lens->sessions);
	mutex_unlock(lens->ctrls.lock);
	return 0;
}

static int cn3927v_close(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct cn3927v *lens = container_of(sd, struct cn3927v, sd);
	struct cn3927v_session *session;

	mutex_lock(lens->ctrls.lock);
	session = cn3927v_find_session(lens, &fh->vfh);
	if (session)
		list_del(&session->entry);
	mutex_unlock(lens->ctrls.lock);
	if (!session)
		return 0;

	if (session->has_focus_ref)
		pm_runtime_put(sd->dev);
	kfree(session);
	return 0;
}

static const struct v4l2_subdev_internal_ops cn3927v_internal_ops = {
	.open = cn3927v_open,
	.close = cn3927v_close,
};

static const struct v4l2_subdev_ops cn3927v_subdev_ops;

static int cn3927v_read_calibration(struct device *dev,
				    struct uke_cn3927v_focus *focus)
{
	struct nvmem_cell *cell;
	size_t size;
	void *value;
	int ret;

	cell = nvmem_cell_get(dev, "focus");
	if (IS_ERR(cell))
		return PTR_ERR(cell);
	value = nvmem_cell_read(cell, &size);
	nvmem_cell_put(cell);
	if (IS_ERR(value))
		return PTR_ERR(value);
	ret = uke_cn3927v_read_focus(value, size, focus);
	kfree_sensitive(value);
	return ret;
}

static int cn3927v_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct uke_cn3927v_focus focus;
	struct cn3927v *lens;
	int near, far, span;
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    client->addr != UKE_CN3927V_ADDRESS)
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;

	ret = cn3927v_read_calibration(dev, &focus);
	if (ret)
		return dev_err_probe(dev, ret, "fitted focus calibration unavailable\n");

	lens = devm_kzalloc(dev, sizeof(*lens), GFP_KERNEL);
	if (!lens)
		return -ENOMEM;
	lens->map = devm_regmap_init_i2c(client, &cn3927v_regmap);
	if (IS_ERR(lens->map))
		return PTR_ERR(lens->map);

	for (i = 0; i < ARRAY_SIZE(cn3927v_supplies); i++) {
		struct device_node *supply __free(device_node) =
			of_parse_phandle(dev->of_node, cn3927v_supplies[i].phandle, 0);
		const char *provider;

		if (!supply || of_property_read_string(supply, "regulator-name", &provider) ||
		    strcmp(provider, cn3927v_supplies[i].provider))
			return dev_err_probe(dev, -EINVAL, "unexpected lens supply %s\n",
					     cn3927v_supplies[i].name);
		lens->supplies[i] = devm_regulator_get_optional(dev, cn3927v_supplies[i].name);
		if (IS_ERR(lens->supplies[i]))
			return dev_err_probe(dev, PTR_ERR(lens->supplies[i]),
					     "missing lens supply %s\n", cn3927v_supplies[i].name);
	}

	v4l2_i2c_subdev_init(&lens->sd, client, &cn3927v_subdev_ops);
	lens->sd.internal_ops = &cn3927v_internal_ops;
	INIT_LIST_HEAD(&lens->sessions);
	lens->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_ASYNC_DEVNODE |
			  V4L2_SUBDEV_FL_HAS_EVENTS;
	lens->sd.entity.function = MEDIA_ENT_F_LENS;
	ret = v4l2_ctrl_handler_init(&lens->ctrls, CN3927V_FOCUS_NUM_CONTROLS);
	if (ret)
		return ret;
	near = focus.macro;
	far = focus.infinity;
	lens->near_direction = near > far ? 1 : -1;
	span = abs(near - far);
	lens->focus[CN3927V_FOCUS_ABSOLUTE] =
		v4l2_ctrl_new_std(&lens->ctrls, &cn3927v_ctrl_ops,
				  V4L2_CID_FOCUS_ABSOLUTE, min(far, near),
				  max(far, near), 1, far);
	lens->focus[CN3927V_FOCUS_RELATIVE] =
		v4l2_ctrl_new_std(&lens->ctrls, &cn3927v_ctrl_ops,
				  V4L2_CID_FOCUS_RELATIVE, -span, span, 1, 0);
	if (lens->ctrls.error) {
		ret = lens->ctrls.error;
		goto free_ctrls;
	}
	lens->focus[CN3927V_FOCUS_ABSOLUTE]->flags |= V4L2_CTRL_FLAG_EXECUTE_ON_WRITE;
	v4l2_ctrl_cluster(CN3927V_FOCUS_NUM_CONTROLS, lens->focus);
	lens->sd.ctrl_handler = &lens->ctrls;
	ret = media_entity_pads_init(&lens->sd.entity, 0, NULL);
	if (ret)
		goto free_ctrls;

	pm_runtime_enable(dev);
	ret = v4l2_async_register_subdev(&lens->sd);
	if (ret)
		goto free_pm;
	return 0;

free_pm:
	pm_runtime_disable(dev);
	media_entity_cleanup(&lens->sd.entity);
free_ctrls:
	v4l2_ctrl_handler_free(&lens->ctrls);
	return ret;
}

static void cn3927v_remove(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct cn3927v *lens = cn3927v_from_dev(dev);
	int ret;

	v4l2_async_unregister_subdev(&lens->sd);
	pm_runtime_disable(dev);
	if (lens->voltage_votes || lens->load_votes || lens->enabled) {
		ret = cn3927v_runtime_suspend(dev);
		if (ret) {
			dev_err(dev, "lens shutdown failed: %d\n", ret);
			ret = cn3927v_power_off(lens);
			if (ret)
				dev_err(dev, "unable to release lens supplies: %d\n", ret);
		}
	}
	pm_runtime_set_suspended(dev);
	media_entity_cleanup(&lens->sd.entity);
	v4l2_ctrl_handler_free(&lens->ctrls);
}

static DEFINE_RUNTIME_DEV_PM_OPS(cn3927v_pm, cn3927v_runtime_suspend,
				cn3927v_runtime_resume, NULL);

static const struct of_device_id cn3927v_of_match[] = {
	{ .compatible = "xiaomi,uke-cn3927v" },
	{ }
};
MODULE_DEVICE_TABLE(of, cn3927v_of_match);

static struct i2c_driver cn3927v_driver = {
	.probe = cn3927v_probe,
	.remove = cn3927v_remove,
	.driver = {
		.name = "uke-cn3927v",
		.of_match_table = cn3927v_of_match,
		.suppress_bind_attrs = true,
		.pm = pm_ptr(&cn3927v_pm),
	},
};
module_i2c_driver(cn3927v_driver);

MODULE_DESCRIPTION("Fitted Uke CN3927V camera lens actuator");
MODULE_LICENSE("GPL");
