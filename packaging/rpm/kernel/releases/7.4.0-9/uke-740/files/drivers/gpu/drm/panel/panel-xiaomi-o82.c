// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental Xiaomi Pad 7 O82 dual-DSI panel candidate for Linux 7.2.9/7.2.10.
 * Native 120 Hz output observed in development build 1.4050; other modes
 * require separate physical tests. Not activated by the normal release.
 * Lifecycle based on the archived O82 draft and upstream nt35950 pattern.
 * Based on linuxgamer/uke-fedora cf4f9317a7fef3e9bdddc36bedcb257fa51b0994.
 * OEM packet types, delays, timing groups and power sequence are retained.
 */
#include <linux/delay.h>
#include <linux/backlight.h>
#include <linux/atomic.h>
#include <linux/firmware.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/iio/consumer.h>
#include <linux/jiffies.h>
#include <linux/ktz8866-uke.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/of_graph.h>
#include <linux/qcom-uke-display.h>
#include <linux/regulator/consumer.h>
#include <linux/unaligned.h>
#include <linux/uke-o82-touch.h>
#include <linux/workqueue.h>
#include <drm/display/drm_dsc_helper.h>
#include <drm/drm_atomic.h>
#include <drm/drm_color_mgmt.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_edid.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_property.h>
#include <drm/drm_vblank.h>
#include <drm/drm_vblank_work.h>
#include <drm/uke-o82-charge-screen.h>
#include <drm/uke-o82-mode.h>
#include <drm/uke-o82-edid.h>
#include <drm/uke-o82-fit.h>
#include <video/mipi_display.h>

static bool batched_on = true;
module_param(batched_on, bool, 0444);
MODULE_PARM_DESC(batched_on,
		 "Use OEM ON and timing-switch batches on O82-36 (default: on)");

static bool compression_status_probe;
module_param(compression_status_probe, bool, 0444);
MODULE_PARM_DESC(compression_status_probe,
		 "Read the fitted O82 DSC status once after stock panel initialization");

static bool explicit_dsc_disable_trial;
module_param(explicit_dsc_disable_trial, bool, 0600);
MODULE_PARM_DESC(explicit_dsc_disable_trial,
		 "Send the standard DSI Compression Mode disable packet in a fitted raw trial");

static bool stock_receiver_init_trial;
module_param(stock_receiver_init_trial, bool, 0600);
MODULE_PARM_DESC(stock_receiver_init_trial,
		 "Run the fitted O82 ON sequence and PPS before the explicit raw-trial DSC disable");

static bool receiver_pixel_format_probe;
module_param(receiver_pixel_format_probe, bool, 0600);
MODULE_PARM_DESC(receiver_pixel_format_probe,
		 "Read O82-42's standard pixel-format status once per stock or raw format before video");

struct o82_command {
	u8 type, last, channel, downstream_flags, delay_ms;
	u16 len;
	const u8 *data;
};

struct o82_profile {
	const struct o82_command *on;
	unsigned int on_count;
	const struct o82_command *switch_commands;
	unsigned int switch_count;
	const struct o82_command *off;
	unsigned int off_count;
};
struct o82_timing {
	unsigned int group;
	struct drm_display_mode mode;
};
#include "o82-data.h"

enum o82_factory_icc_kind {
	O82_FACTORY_ICC_SRGB_D65,
	O82_FACTORY_ICC_P3_D65,
	O82_FACTORY_ICC_COUNT,
};

struct o82_factory_icc {
	const struct firmware *firmware;
	unsigned long retry;
	int error;
};

struct o82_panel {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi[2];
	struct drm_dsc_config dsc;
	struct regulator *supplies[3];
	struct gpio_desc *reset;
	struct gpio_descs *esd_gpios;
	struct drm_connector *esd_connector;
	struct mutex esd_lock;
	unsigned int esd_epoch;
	u64 esd_events[2], esd_errors, esd_reports, esd_blocked, esd_recovered;
	int esd_irqs[2];
	bool esd_armed;
	bool esd_fault;
	bool esd_stopping;
	struct drm_connector *connector;
	struct drm_connector *ambient_connector;
	struct delayed_work ambient_work;
	struct mutex factory_icc_lock;
	struct o82_factory_icc factory_icc[O82_FACTORY_ICC_COUNT];
	unsigned int ambient_generation, ambient_reference;
	s32 ambient_filtered, ambient_applied;
	u32 ambient_applied_settings;
	u64 ambient_last_sample;
	bool ambient_on, ambient_correcting;
	struct backlight_device *backlight;
	struct drm_vblank_work first_frame_work;
	struct drm_crtc *first_frame_crtc;
	u64 first_frame_target;
	struct mutex lock;
	struct mutex abm_lock;
	const struct o82_profile *profiles, *active;
	unsigned int enabled_supplies;
	unsigned int loaded_supplies;
	unsigned int applied_abm_level;
	unsigned int requested_abm_level;
	bool abm_valid;
	u64 abm_changes, abm_errors, abm_restore_errors;
	bool reset_output;
	bool prepared;
	bool gesture_retained;
	bool first_frame_initialized;
	bool removing;
	bool charge_screen;
	bool initial_60hz_only;
	bool initial_120hz_only;
	bool oem_refresh_modes;
	bool compression_status_attempted;
	u8 receiver_format_samples;
	bool raw_active;
	atomic64_t touch_state;
	struct work_struct touch_frame_work;
	spinlock_t touch_frame_lock;
	u64 touch_frame_generation, touch_frame_stamp, touch_frame_interval;
	struct mutex touch_lock;
	struct blocking_notifier_head touch_notifiers;
	struct notifier_block bark_notifier;
	struct work_struct bark_work;
	atomic64_t bark_request;
	bool bark_blank, bark_registered;
};

#include "panel-xiaomi-o82-ambient.h"
#include "panel-xiaomi-o82-factory-icc.h"

static bool o82_is_charge_screen(struct device_node *node)
{
	struct device_node *selector, *panel;
	bool selected = false;

	if (!of_machine_is_compatible("xiaomi,uke"))
		return false;

	selector = of_find_node_by_path("/soc/charge-screen");
	if (!selector)
		return false;
	if (of_property_count_u32_elems(selector, "panel") == 1) {
		panel = of_parse_phandle(selector, "panel", 0);
		selected = panel && panel == node;
		of_node_put(panel);
	}
	of_node_put(selector);
	return selected;
}

static void o82_set_charge_screen(struct o82_panel *ctx,
				 enum uke_o82_charge_screen_state state)
{
	if (!ctx->charge_screen)
		return;

	mutex_lock(&ctx->touch_lock);
	if (!ctx->removing)
		uke_o82_charge_screen_publish(state);
	mutex_unlock(&ctx->touch_lock);
}

static void o82_esd_mask_locked(struct o82_panel *ctx)
{
	int i;

	if (!ctx->esd_armed)
		return;

	ctx->esd_armed = false;
	for (i = 0; i < ARRAY_SIZE(ctx->esd_irqs); i++)
		disable_irq_nosync(ctx->esd_irqs[i]);
}

static void o82_esd_disarm(struct o82_panel *ctx, bool stop)
{
	struct drm_connector *connector;
	int i;

	mutex_lock(&ctx->esd_lock);
	if (stop)
		ctx->esd_stopping = true;
	o82_esd_mask_locked(ctx);
	connector = ctx->esd_connector;
	ctx->esd_connector = NULL;
	ctx->esd_epoch++;
	mutex_unlock(&ctx->esd_lock);

	if (connector)
		drm_connector_put(connector);
	/* Only removal and shutdown can wait without holding panel/DRM locks. */
	if (stop && ctx->esd_gpios)
		for (i = 0; i < ARRAY_SIZE(ctx->esd_irqs); i++)
			synchronize_irq(ctx->esd_irqs[i]);
}

static irqreturn_t o82_esd_irq(int irq, void *data)
{
	struct o82_panel *ctx = data;
	struct drm_connector *connector;
	unsigned int epoch;
	int i, asserted;
	bool notify = false;

	mutex_lock(&ctx->esd_lock);
	if (!ctx->esd_armed)
		goto stale;

	for (i = 0; i < ARRAY_SIZE(ctx->esd_irqs); i++)
		if (ctx->esd_irqs[i] == irq)
			break;
	if (i == ARRAY_SIZE(ctx->esd_irqs))
		goto stale;
	asserted = gpiod_get_value_cansleep(ctx->esd_gpios->desc[i]);
	if (!asserted)
		goto stale;
	/* Keep the same fail-closed recovery for an unreadable input. */
	if (asserted < 0)
		ctx->esd_errors++;
	else
		ctx->esd_events[i]++;

	o82_esd_mask_locked(ctx);
	WRITE_ONCE(ctx->esd_fault, true);
	connector = ctx->esd_connector;
	drm_connector_get(connector);
	epoch = ctx->esd_epoch;
	mutex_unlock(&ctx->esd_lock);

	/* Keep the generation check and link update under the same locks. */
	drm_modeset_lock(&connector->dev->mode_config.connection_mutex, NULL);
	mutex_lock(&ctx->esd_lock);
	if (ctx->esd_epoch == epoch && !drm_connector_is_unregistered(connector) &&
	    connector->state && connector->state->crtc &&
	    connector->state->link_status != DRM_MODE_LINK_STATUS_BAD) {
		connector->state->link_status = DRM_MODE_LINK_STATUS_BAD;
		ctx->esd_reports++;
		notify = true;
	}
	mutex_unlock(&ctx->esd_lock);
	drm_modeset_unlock(&connector->dev->mode_config.connection_mutex);

	if (notify)
		drm_kms_helper_connector_hotplug_event(connector);
	drm_connector_put(connector);
	return IRQ_HANDLED;

stale:
	mutex_unlock(&ctx->esd_lock);
	return IRQ_HANDLED;
}

/* A latched fault must clear on both inputs before light and again at handoff. */
static int o82_esd_recheck_locked(struct o82_panel *ctx)
{
	unsigned int i;

	lockdep_assert_held(&ctx->esd_lock);
	if (ctx->esd_stopping)
		return -ESHUTDOWN;
	if (!ctx->esd_fault)
		return 0;
	if (!ctx->esd_gpios)
		return -EIO;

	for (i = 0; i < ARRAY_SIZE(ctx->esd_irqs); i++) {
		int asserted = gpiod_get_value_cansleep(ctx->esd_gpios->desc[i]);

		if (asserted) {
			ctx->esd_blocked++;
			dev_warn(&ctx->dsi[0]->dev,
				 "O82 ESD input %u still asserted or unreadable after reset (%d)\n",
				 i, asserted);
			return asserted < 0 ? asserted : -EIO;
		}
	}
	return 0;
}

static int o82_esd_before_light(struct o82_panel *ctx)
{
	int ret;

	mutex_lock(&ctx->esd_lock);
	ret = o82_esd_recheck_locked(ctx);
	mutex_unlock(&ctx->esd_lock);
	return ret;
}

static int o82_esd_arm_locked(struct o82_panel *ctx)
{
	struct drm_connector *connector = READ_ONCE(ctx->connector);
	unsigned int i;
	int ret;

	lockdep_assert_held(&ctx->esd_lock);
	if (ctx->esd_connector)
		return ctx->esd_connector == connector && ctx->esd_armed &&
		       !ctx->esd_stopping && !ctx->esd_fault ? 0 : -EIO;
	ret = o82_esd_recheck_locked(ctx);
	if (ret || !ctx->esd_gpios)
		return ret;
	if (!connector)
		return -ENODEV;

	if (ctx->esd_fault) {
		ctx->esd_recovered++;
		WRITE_ONCE(ctx->esd_fault, false);
	}

	ctx->esd_connector = connector;
	drm_connector_get(connector);
	ctx->esd_armed = true;
	for (i = 0; i < ARRAY_SIZE(ctx->esd_irqs); i++)
		enable_irq(ctx->esd_irqs[i]);
	return 0;
}

static int o82_esd_init(struct device *dev, struct o82_panel *ctx)
{
	struct gpio_descs *gpios;
	int i, ret;

	gpios = devm_gpiod_get_array_optional(dev, "esd", GPIOD_IN);
	if (IS_ERR_OR_NULL(gpios))
		return PTR_ERR_OR_ZERO(gpios);

	if (gpios->ndescs != ARRAY_SIZE(ctx->esd_irqs))
		return -EINVAL;

	for (i = 0; i < gpios->ndescs; i++) {
		ret = gpiod_to_irq(gpios->desc[i]);
		if (ret < 0)
			return ret;
		ctx->esd_irqs[i] = ret;
		ret = devm_request_threaded_irq(dev, ctx->esd_irqs[i], NULL,
					      o82_esd_irq, IRQF_TRIGGER_HIGH |
					      IRQF_ONESHOT | IRQF_NO_AUTOEN,
					      dev_name(dev), ctx);
		if (ret)
			return ret;
	}

	ctx->esd_gpios = gpios;
	return 0;
}

static void o82_begin_remove(struct o82_panel *ctx)
{
	if (ctx->bark_registered) {
		uke_o82_bark_unregister(&ctx->bark_notifier);
		ctx->bark_registered = false;
		cancel_work_sync(&ctx->bark_work);
	}
	o82_esd_disarm(ctx, true);
	mutex_lock(&ctx->lock);
	mutex_lock(&ctx->touch_lock);
	ctx->removing = true;
	o82_ambient_stop(ctx);
	if (ctx->charge_screen)
		uke_o82_charge_screen_publish(UKE_O82_CHARGE_SCREEN_UNKNOWN);
	mutex_unlock(&ctx->touch_lock);
	mutex_unlock(&ctx->lock);
	disable_work_sync(&ctx->touch_frame_work);
	o82_ambient_fini(ctx);
	o82_factory_icc_fini(ctx);
}

static void o82_touch_state(struct o82_panel *ctx, bool reset, bool ready)
{
	u64 state;

	/* First-frame work runs after .enable; followers alone are too early. */
	mutex_lock(&ctx->touch_lock);
	state = (u64)atomic64_read(&ctx->touch_state) & ~1ULL;
	if (reset)
		state += 2;
	state |= ready;
	atomic64_set(&ctx->touch_state, state);
	blocking_notifier_call_chain(&ctx->touch_notifiers, 0, &state);
	sysfs_notify(&ctx->dsi[0]->dev.kobj, NULL, "touch_reset_state");
	mutex_unlock(&ctx->touch_lock);
}

static int o82_touch_gesture(struct o82_panel *ctx, unsigned long event)
{
	u64 state;
	int ret;

	mutex_lock(&ctx->touch_lock);
	state = atomic64_read(&ctx->touch_state);
	ret = blocking_notifier_call_chain(&ctx->touch_notifiers, event, &state);
	mutex_unlock(&ctx->touch_lock);
	return ret;
}

/*
 * Early blank uses the paired backlight while DRM owns the scanout.
 * Leave ESD armed and keep the touch firmware running. Only the DRM
 * disable/unprepare path may send sleep commands or drop supplies.
 */
static void o82_bark_apply(struct o82_panel *ctx)
{
	u64 request;
	int ret;

	lockdep_assert_held(&ctx->lock);
	lockdep_assert_held(&ctx->esd_lock);
	request = atomic64_read(&ctx->bark_request);
	if (ctx->removing || !ctx->prepared || ctx->gesture_retained ||
	    ctx->esd_stopping || !ctx->esd_armed || ctx->esd_fault ||
	    !(atomic64_read(&ctx->touch_state) & 1))
		return;

	if (request) {
		if (request != atomic64_read(&ctx->touch_state) ||
		    ctx->bark_blank || backlight_is_blank(ctx->backlight))
			return;
		o82_touch_gesture(ctx, UKE_O82_TOUCH_MUTE);
		ret = backlight_disable(ctx->backlight);
		if (!ret) {
			ctx->bark_blank = true;
			o82_set_charge_screen(ctx, UKE_O82_CHARGE_SCREEN_BLANK);
			return;
		}
		/* The core changed its blank flag before calling the driver. */
		dev_warn(&ctx->dsi[0]->dev, "O82 early blank failed: %d\n", ret);
	} else if (!ctx->bark_blank) {
		return;
	}

	ret = backlight_enable(ctx->backlight);
	if (ret) {
		ctx->bark_blank = true;
		o82_set_charge_screen(ctx, UKE_O82_CHARGE_SCREEN_UNKNOWN);
		/* A failed enable must not unmask input or leave the core lit. */
		backlight_disable(ctx->backlight);
		dev_err(&ctx->dsi[0]->dev, "O82 early blank restore failed: %d\n", ret);
		return;
	}
	ctx->bark_blank = false;
	o82_touch_gesture(ctx, UKE_O82_TOUCH_UNMUTE);
	o82_set_charge_screen(ctx, UKE_O82_CHARGE_SCREEN_UNBLANK);
}

static void o82_bark_work(struct work_struct *work)
{
	struct o82_panel *ctx = container_of(work, struct o82_panel, bark_work);

	mutex_lock(&ctx->lock);
	mutex_lock(&ctx->esd_lock);
	o82_bark_apply(ctx);
	mutex_unlock(&ctx->esd_lock);
	mutex_unlock(&ctx->lock);
}

static int o82_bark_changed(struct notifier_block *nb, unsigned long held, void *data)
{
	struct o82_panel *ctx = container_of(nb, struct o82_panel, bark_notifier);

	atomic64_set(&ctx->bark_request, held ? atomic64_read(&ctx->touch_state) : 0);
	queue_work(system_freezable_wq, &ctx->bark_work);
	return NOTIFY_OK;
}

static int o82_send(struct o82_panel *ctx, const struct o82_command *cmd, bool lpm)
{
	struct mipi_dsi_msg msg = {
		.channel = cmd->channel,
		.type = cmd->type,
		.flags = lpm ? MIPI_DSI_MSG_USE_LPM : 0,
		.tx_len = cmd->len,
		.tx_buf = cmd->data,
	};
	int i;
	ssize_t ret = 0;

	/* OEM flag 0x40 batches commands, not ACK. Serialize instead. In MSM
	 * sync mode DSI0 writes are acknowledged without transmission; DSI1
	 * triggers both links. Sending to both also supports non-sync hosts.
	 */
	for (i = 0; i < ARRAY_SIZE(ctx->dsi); i++) {
		struct mipi_dsi_host *host = ctx->dsi[i]->host;

		ret = host->ops->transfer(host, &msg);
		/* MSM returns padded DMA packet bytes; other hosts return payload bytes. */
		if (ret < cmd->len) {
			dev_err(&ctx->dsi[i]->dev,
				"O82 transfer failed: link=%d type=%#x opcode=%#x len=%u lpm=%d result=%zd\n",
				i, cmd->type, cmd->data[0], cmd->len, lpm, ret);
			if (ret >= 0)
				ret = -EIO;
			break;
		}
	}
	/* A failed transfer may have reached the panel: preserve settle delays. */
	if (cmd->delay_ms)
		msleep(cmd->delay_ms);
	return ret < 0 ? ret : 0;
}

static int o82_off(struct o82_panel *ctx)
{
	int i, ret, first_error = 0;

	for (i = 0; i < ctx->active->off_count; i++) {
		ret = o82_send(ctx, &ctx->active->off[i], true);
		if (ret && !first_error)
			first_error = ret;
	}
	return first_error;
}

/* Exact O82 micommon CABC modes: off/UI/still/movie. Bias-min shares UI. */
static const u8 o82_abm_modes[] = { 0, 1, 1, 2, 3 };

static int o82_apply_abm(struct o82_panel *ctx, unsigned int level)
{
	const u8 page[] = { 0xff, 0x10 };
	u8 value[] = { 0x55, 0 };
	struct o82_command command = {
		.type = MIPI_DSI_DCS_SHORT_WRITE_PARAM,
		.len = sizeof(page), .data = page,
	};
	int ret;

	if (level >= ARRAY_SIZE(o82_abm_modes))
		return -EINVAL;
	value[1] = o82_abm_modes[level];
	ret = o82_send(ctx, &command, true);
	if (ret)
		return ret;
	command.data = value;
	return o82_send(ctx, &command, true);
}

static int o82_abm_apply_locked(struct o82_panel *ctx, unsigned int level)
{
	int ret = 0, rollback;

	lockdep_assert_held(&ctx->abm_lock);
	if (level > 4)
		return -EINVAL;
	if (!ctx->abm_valid || ctx->applied_abm_level >= ARRAY_SIZE(o82_abm_modes))
		return -EIO;
	if (o82_abm_modes[level] == o82_abm_modes[ctx->applied_abm_level]) {
		ctx->applied_abm_level = level;
		return 0;
	}
	ret = o82_apply_abm(ctx, level);
	if (!ret) {
		ctx->applied_abm_level = level;
		ctx->abm_changes++;
	} else {
		ctx->abm_errors++;
		/* One bounded restore; never reset or blank the running panel. */
		rollback = o82_apply_abm(ctx, ctx->applied_abm_level);
		if (rollback) {
			ctx->abm_restore_errors++;
			ctx->abm_valid = false;
			dev_err(&ctx->dsi[0]->dev,
				"O82 ABM restore failed: %d; updates wait for next prepare\n",
				rollback);
		}
	}
	return ret;
}

static int o82_abm_update(struct drm_panel *panel, unsigned int level)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	int ret = 0;

	if (level > 4)
		return -EINVAL;
	mutex_lock(&ctx->lock);
	if (ctx->removing || ctx->gesture_retained) {
		ret = -ESHUTDOWN;
		goto out;
	}
	if (!ctx->prepared) {
		ret = -EHOSTDOWN;
		goto out;
	}
	mutex_lock(&ctx->abm_lock);
	ctx->requested_abm_level = level;
	/* The existing first-frame worker owns commands until it marks ready. */
	if (atomic64_read(&ctx->touch_state) & 1) {
		/* A faulted live link needs a full modeset before new commands. */
		if (READ_ONCE(ctx->esd_fault))
			ret = -EIO;
		else
			ret = o82_abm_apply_locked(ctx, level);
	}
	mutex_unlock(&ctx->abm_lock);
out:
	mutex_unlock(&ctx->lock);
	return ret;
}

static int o82_abm_first_frame_complete(struct o82_panel *ctx)
{
	int ret;

	/*
	 * Disable waits for this work with ctx->lock held. Use the same inner
	 * lock order as panel_health and serialize readiness with the ESD IRQ.
	 */
	mutex_lock(&ctx->abm_lock);
	mutex_lock(&ctx->esd_lock);
	ret = o82_esd_arm_locked(ctx);
	if (ret)
		goto out;

	ret = o82_abm_apply_locked(ctx, ctx->requested_abm_level);
	if (ret)
		dev_err(&ctx->dsi[0]->dev, "O82 deferred ABM update failed: %d\n", ret);
	/* An ABM error has its own rollback and must not blank a healthy link. */
	o82_touch_state(ctx, false, true);
	o82_set_charge_screen(ctx, UKE_O82_CHARGE_SCREEN_UNBLANK);
	ret = 0;
out:
	mutex_unlock(&ctx->esd_lock);
	mutex_unlock(&ctx->abm_lock);
	return ret;
}

static bool o82_use_on_batches(const struct o82_panel *ctx)
{
	return ctx->initial_120hz_only ||
		(ctx->oem_refresh_modes &&
		 (ctx->profiles == o82_42_02_0b_profiles ||
		  (ctx->profiles == o82_36_02_0a_profiles && batched_on)));
}

static int o82_lp_batch(struct o82_panel *ctx,
			const struct o82_command *commands, unsigned int count)
{
	struct mipi_dsi_msg msgs[4] = { };
	unsigned int i;

	if (!(ctx->initial_120hz_only || ctx->oem_refresh_modes) ||
	    (ctx->active != &ctx->profiles[0] &&
	     !(ctx->oem_refresh_modes && (ctx->active == &ctx->profiles[1] ||
					ctx->active == &ctx->profiles[2]))) ||
	    (count != 2 && count != 4))
		return -EINVAL;
	for (i = 0; i < count; i++) {
		const struct o82_command *cmd = &commands[i];

		if (cmd->delay_ms || cmd->downstream_flags != (i == count - 1 ? 0 : BIT(6)))
			return -EINVAL;
		msgs[i] = (struct mipi_dsi_msg) {
			.channel = cmd->channel, .type = cmd->type,
			.flags = MIPI_DSI_MSG_USE_LPM, .tx_len = cmd->len,
			.tx_buf = cmd->data,
		};
	}
	return qcom_uke_dsi_lp_batch(ctx->dsi[0], msgs, count);
}

/* The fitted O82-42's 60 and 30 Hz profiles use the same DSC enable group. */
static bool o82_raw_omit_dsc(const struct o82_profile *profile)
{
	static const u8 expected[4][17] = {
		{ 0x90, 0x03 },
		{ 0x91, 0xab, 0x28, 0x00, 0x18, 0xd2, 0x00, 0x02, 0xb2,
		  0x02, 0x9f, 0x00, 0x0b, 0x04, 0x86, 0x02, 0xdc },
		{ 0x92, 0x10, 0xf0 },
		{ 0x9d, 0x01 },
	};
	static const u8 sizes[] = { 2, 17, 3, 2 };
	unsigned int i;

	if ((profile != &o82_42_02_0b_profiles[0] &&
	     profile != &o82_42_02_0b_profiles[2]) || profile->on_count != 108)
		return false;
	for (i = 0; i < ARRAY_SIZE(sizes); i++) {
		const struct o82_command *cmd = &profile->on[100 + i];

		if (cmd->len != sizes[i] || !cmd->data ||
		    memcmp(cmd->data, expected[i], cmd->len))
			return false;
	}
	return true;
}

static int o82_on_batch(struct o82_panel *ctx, bool raw)
{
	struct mipi_dsi_msg msgs[31] = { };
	const struct o82_profile *profile = ctx->active;
	bool pa = ctx->profiles == o82_36_02_0a_profiles;
	unsigned int commands = pa ? 171 : 108;
	unsigned int i, count = 0, bytes = 0, chunks = 0, total = 0;
	int ret;

	if (!(ctx->initial_120hz_only || ctx->oem_refresh_modes) ||
	    (profile != &ctx->profiles[0] &&
	     !(ctx->oem_refresh_modes && (profile == &ctx->profiles[1] ||
					profile == &ctx->profiles[2]))) ||
	    profile->on_count != commands)
		return -EINVAL;
	/* Reject changed metadata before the first ON chunk can reach the panel. */
	for (i = 0; i < profile->on_count; i++) {
		const struct o82_command *cmd = &profile->on[i];
		bool terminal = i == 6 || i == 12 || i == 74 ||
			(pa ? i == 157 || i >= 168 : i >= 105);

		if (cmd->type != MIPI_DSI_DCS_LONG_WRITE || cmd->channel ||
		    !cmd->data || !cmd->len || cmd->len > 17 ||
		    cmd->downstream_flags != (terminal ? 0 : BIT(6)) ||
		    cmd->delay_ms != (i == commands - 2 ? 120 : 0))
			return -EINVAL;
		count++;
		bytes += ALIGN(cmd->len + 4, 4);
		if (terminal || bytes > 240) {
			if (count > ARRAY_SIZE(msgs) || bytes > 248)
				return -E2BIG;
			chunks++;
			total += bytes;
			count = bytes = 0;
		}
	}
	if (count || chunks != (pa ? 10 : 8) || total != (pa ? 1448 : 884))
		return -EINVAL;
	if (raw && !o82_raw_omit_dsc(profile))
		return -EINVAL;
	chunks = total = 0;
	for (i = 0; i < profile->on_count; i++) {
		const struct o82_command *cmd = &profile->on[i];

		if (count == ARRAY_SIZE(msgs))
			return -E2BIG;
		if (!raw || i < 100 || i > 103) {
			msgs[count++] = (struct mipi_dsi_msg) {
				.channel = cmd->channel, .type = cmd->type,
				.flags = MIPI_DSI_MSG_USE_LPM, .tx_len = cmd->len,
				.tx_buf = cmd->data,
			};
			total += ALIGN(cmd->len + 4, 4);
		}
		bytes += ALIGN(cmd->len + 4, 4);
		/* OEM includes the nonterminal packet crossing240 in this DMA. */
		if (!(cmd->downstream_flags & BIT(6)) || bytes > 240) {
			ret = qcom_uke_dsi_on_batch(ctx->dsi[0], msgs, count);
			/* A failed DMA may still reach the panel; preserve its settle delay. */
			if (cmd->delay_ms)
				msleep(cmd->delay_ms);
			if (ret) {
				dev_err(&ctx->dsi[0]->dev,
					"O82 ON batch failed: command=%u chunk=%u bytes=%u result=%d\n",
					i, chunks, bytes, ret);
				return ret;
			}
			chunks++;
			count = bytes = 0;
		}
	}
	dev_info(&ctx->dsi[0]->dev,
		 "Uke O82 LP ON batching complete: commands=%u chunks=%u bytes=%u\n",
		 commands - (raw ? 4 : 0), chunks, total);
	return 0;
}

static int o82_power_off(struct o82_panel *ctx)
{
	int i, ret, first_error = 0;

	o82_touch_gesture(ctx, UKE_O82_TOUCH_RELEASE);
	ctx->gesture_retained = false;
	o82_touch_state(ctx, false, false);
	if (ctx->reset_output)
		gpiod_set_value_cansleep(ctx->reset, 0);
	for (i = ARRAY_SIZE(ctx->supplies) - 1; i >= 0; i--) {
		if (ctx->enabled_supplies & BIT(i)) {
			ret = regulator_disable(ctx->supplies[i]);
			if (ret && !first_error)
				first_error = ret;
			if (!ret)
				ctx->enabled_supplies &= ~BIT(i);
		}
		if (!(ctx->enabled_supplies & BIT(i)) && (ctx->loaded_supplies & BIT(i))) {
			ret = regulator_set_load(ctx->supplies[i], 0);
			if (ret && !first_error)
				first_error = ret;
			if (!ret)
				ctx->loaded_supplies &= ~BIT(i);
		}
		msleep(2);
	}
	return first_error;
}

static void o82_read_compression_status(struct o82_panel *ctx)
{
	struct mipi_dsi_device *dsi = ctx->dsi[0];
	unsigned long mode_flags;
	ssize_t ret;
	u8 status = 0;

	lockdep_assert_held(&ctx->lock);
	if (!compression_status_probe || ctx->compression_status_attempted ||
	    !ctx->oem_refresh_modes ||
	    !of_device_is_compatible(dsi->dev.of_node, "xiaomi,o82-42-02-0b"))
		return;

	ctx->compression_status_attempted = true;
	/* Use the OEM command master and HS transfer, before starting video. */
	mode_flags = dsi->mode_flags;
	dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
	ret = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_COMPRESSION_MODE, &status,
			       sizeof(status));
	dsi->mode_flags = mode_flags;

	if (ret != 1) {
		dev_info(&dsi->dev, "O82 DSC receiver status unavailable: %zd\n", ret);
		return;
	}
	if (status & (BIT(7) | BIT(6) | BIT(3))) {
		dev_info(&dsi->dev, "O82 DSC receiver status invalid: %#x\n", status);
		return;
	}
	dev_info(&dsi->dev, "O82 DSC receiver status: value=%#x enabled=%d\n",
		 status, !!(status & BIT(0)));
}

static void o82_read_receiver_pixel_format(struct o82_panel *ctx,
					   const struct drm_display_mode *mode)
{
	static const char * const profiles[] = { "DSC", "RGB888", "RGB101010" };
	struct mipi_dsi_device *dsi = ctx->dsi[0];
	unsigned long mode_flags;
	unsigned int sample = 0;
	ssize_t ret;
	u8 value = 0;

	lockdep_assert_held(&ctx->lock);
	if (!READ_ONCE(receiver_pixel_format_probe) ||
	    !qcom_uke_o82_raw_trial_panel(dsi->dev.of_node))
		return;
	if (qcom_uke_o82_rgb888_link_mode(mode))
		sample = 1;
	else if (qcom_uke_o82_rgb101010_link_mode(mode))
		sample = 2;
	if (ctx->receiver_format_samples & BIT(sample))
		return;
	ctx->receiver_format_samples |= BIT(sample);

	/* The fitted OEM read path uses the HS command master before video. */
	mode_flags = dsi->mode_flags;
	dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
	ret = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_PIXEL_FORMAT, &value, sizeof(value));
	dsi->mode_flags = mode_flags;
	if (ret == 1)
		dev_info(&dsi->dev, "O82 receiver pixel format (%s): %#x\n", profiles[sample], value);
	else
		dev_info(&dsi->dev, "O82 receiver pixel format (%s) unavailable: %zd\n", profiles[sample], ret);
}

static void o82_readback(struct o82_panel *ctx, bool post_frame)
{
	static const u8 registers[] = {
		0xda, MIPI_DCS_GET_POWER_MODE, MIPI_DCS_GET_PIXEL_FORMAT,
		MIPI_DCS_GET_DISPLAY_MODE, MIPI_DCS_GET_SIGNAL_MODE,
		MIPI_DCS_GET_DIAGNOSTIC_RESULT,
		MIPI_DCS_GET_CONTROL_DISPLAY,
	};
	/* Exact Uke OEM reads use command-master DSI0, not the secondary link. */
	struct mipi_dsi_device *dsi = ctx->dsi[0];
	unsigned int count = post_frame ? ARRAY_SIZE(registers) : 2;
	int i;

	/* Isolate initial120 optics from advisory bus-turnaround traffic. */
	if (ctx->initial_120hz_only || ctx->oem_refresh_modes)
		return;

	for (i = 0; i < count; i++) {
		unsigned long mode_flags = dsi->mode_flags;
		u8 value = 0;
		ssize_t ret;

		/* OEM build-ID reads use HS; restore the original flags afterward. */
		dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
		ret = mipi_dsi_dcs_read(dsi, registers[i], &value, sizeof(value));
		dsi->mode_flags = mode_flags;
		if (ret == 1)
			dev_info(&dsi->dev,
				 "O82 readback: link=0 cmd=%#x hs result=%zd value=%#x phase=%s\n",
				 registers[i], ret, value, post_frame ? "post-frame" : "pre-video");
		else
			dev_warn(&dsi->dev,
				 "O82 readback: link=0 cmd=%#x hs result=%zd value=unavailable phase=%s\n",
				 registers[i], ret, post_frame ? "post-frame" : "pre-video");
		if (post_frame && ret != 1)
			return;
	}
}

static int o82_read_initial_mode(struct o82_panel *ctx, struct device_node *node)
{
	ctx->initial_60hz_only = of_property_read_bool(node, "xiaomi,initial-60hz-only");
	ctx->initial_120hz_only = of_property_read_bool(node, "xiaomi,initial-120hz-only");
	ctx->oem_refresh_modes = of_property_read_bool(node, "xiaomi,oem-refresh-modes");
	if ((ctx->initial_60hz_only && ctx->initial_120hz_only) ||
	    (ctx->oem_refresh_modes && (ctx->initial_60hz_only || ctx->initial_120hz_only)) ||
	    (ctx->initial_120hz_only &&
	     !of_device_is_compatible(node, "xiaomi,o82-42-02-0b")) ||
	    (ctx->oem_refresh_modes &&
	     !of_device_is_compatible(node, "xiaomi,o82-42-02-0b") &&
	     !of_device_is_compatible(node, "xiaomi,o82-36-02-0a")))
		return -EINVAL;
	return 0;
}

static void o82_wait_power_up(const struct o82_panel *ctx, unsigned long usecs,
			      unsigned long slack)
{
	if (ctx->oem_refresh_modes && ctx->profiles == o82_42_02_0b_profiles)
		usleep_range(usecs, usecs + slack);
	else
		fsleep(usecs);
}

static int o82_prepare_locked(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	struct drm_dsc_picture_parameter_set pps;
	const struct o82_command pps_cmd = {
		.type = MIPI_DSI_PICTURE_PARAMETER_SET,
		.len = sizeof(pps), .data = (const u8 *)&pps,
	};
	int i, ret;
	const struct drm_display_mode *mode;
	const struct o82_profile *profile = NULL;
	bool raw, disable_dsc, stock_receiver;

	if (ctx->removing)
		return -ESHUTDOWN;
	if (!ctx->connector || !ctx->connector->state ||
	    !ctx->connector->state->crtc || !ctx->connector->state->crtc->state) {
		dev_err(&ctx->dsi[0]->dev, "O82 prepare has no active connector state\n");
		return -EINVAL;
	}
	mode = &ctx->connector->state->crtc->state->adjusted_mode;
	raw = qcom_uke_o82_raw_link_mode(mode);
	disable_dsc = raw && READ_ONCE(explicit_dsc_disable_trial);
	stock_receiver = disable_dsc && READ_ONCE(stock_receiver_init_trial);
	if (raw) {
		if (!qcom_uke_o82_raw_trial_panel(ctx->dsi[0]->dev.of_node))
			return -EINVAL;
		if (mode->vdisplay == O82_NATIVE_HEIGHT)
			profile = &o82_42_02_0b_profiles[2];
		else
			profile = &o82_42_02_0b_profiles[0];
	} else if (qcom_uke_o82_dsc_cadence_link_mode(mode)) {
		if (!qcom_uke_o82_raw_trial_panel(ctx->dsi[0]->dev.of_node))
			return -EOPNOTSUPP;
		profile = drm_mode_equal(mode, &qcom_uke_o82_dsc_cadence_30hz) ?
			&o82_42_02_0b_profiles[2] : &o82_42_02_0b_profiles[0];
	}
	for (i = 0; i < ARRAY_SIZE(o82_modes); i++) {
		/* The isolated OEM 120 Hz comparison must not power another mode. */
		if (ctx->initial_120hz_only && drm_mode_vrefresh(&o82_modes[i].mode) != 120)
			continue;
		if (drm_mode_equal(mode, &o82_modes[i].mode)) {
			profile = &ctx->profiles[o82_modes[i].group];
			break;
		}
	}
	if (!profile) {
		dev_err(&ctx->dsi[0]->dev, "O82 prepare mode rejected: %dx%d clock=%d htotal=%d vtotal=%d\n",
			mode->hdisplay, mode->vdisplay, mode->clock, mode->htotal, mode->vtotal);
		return -EINVAL;
	}

	if (ctx->prepared)
		return ctx->active == profile && ctx->raw_active == raw ? 0 : -EBUSY;
	if (ctx->dsc.pic_width != 3200 || ctx->dsc.pic_height != 2136 ||
	    ctx->dsc.slice_width != 800 || ctx->dsc.slice_height != 24 ||
	    ctx->dsc.rc_model_size != 8192 || ctx->dsc.initial_dec_delay != 690 ||
	    ctx->dsc.first_line_bpg_offset != 13 ||
	    ctx->dsc.rc_range_params[0].range_max_qp != 8)
		return -EINVAL;
	if (ctx->gesture_retained) {
		ret = o82_power_off(ctx);
		if (ret)
			return ret;
	}
	/* Do not accumulate enable references after a failed power-down. */
	if (ctx->enabled_supplies || ctx->loaded_supplies)
		return -EBUSY;
	ret = backlight_disable(ctx->backlight);
	if (ret)
		return ret;
	ctx->active = profile;
	/* Keep the supply and RESX minima without rounding to scheduler ticks. */
	for (i = 0; i < ARRAY_SIZE(ctx->supplies); i++) {
		ret = regulator_set_load(ctx->supplies[i], 300000);
		if (ret < 0) {
			dev_err(&ctx->dsi[0]->dev, "O82 supply[%d] load failed: %d\n", i, ret);
			goto rollback_supplies;
		}
		ctx->loaded_supplies |= BIT(i);
		ret = regulator_enable(ctx->supplies[i]);
		if (ret) {
			dev_err(&ctx->dsi[0]->dev, "O82 supply[%d] enable failed: %d\n", i, ret);
			goto rollback_supplies;
		}
		ctx->enabled_supplies |= BIT(i);
		o82_wait_power_up(ctx, 2000, 100);
	}
	/* ASIS at probe preserves splash; establish direction before first toggle. */
	/* O82 RESX is also the NT36532 reset; firmware must follow completed DSI setup. */
	o82_touch_state(ctx, true, false);
	ret = gpiod_direction_output(ctx->reset, 0);
	if (ret) {
		dev_err(&ctx->dsi[0]->dev, "O82 reset direction failed: %d\n", ret);
		goto rollback_supplies;
	}
	ctx->reset_output = true;
	o82_wait_power_up(ctx, 10000, 200);
	gpiod_set_value_cansleep(ctx->reset, 1);
	o82_wait_power_up(ctx, 3000, 100);
	gpiod_set_value_cansleep(ctx->reset, 0);
	o82_wait_power_up(ctx, 3000, 100);
	gpiod_set_value_cansleep(ctx->reset, 1);
	o82_wait_power_up(ctx, 15000, 200);
	if (o82_use_on_batches(ctx)) {
		ret = o82_on_batch(ctx, raw && !stock_receiver);
		if (ret)
			goto failed_on;
	} else {
		for (i = 0; i < profile->on_count; i++) {
			ret = o82_send(ctx, &profile->on[i], true);
			if (ret) {
				dev_err(&ctx->dsi[0]->dev, "O82 prepare command[%d] failed: %d\n", i, ret);
				goto failed_on;
			}
		}
	}
	/* OEM panel PPS describes the full picture, independently of encoder split. */
	if (!raw || stock_receiver) {
		drm_dsc_pps_payload_pack(&pps, &ctx->dsc);
		ret = o82_send(ctx, &pps_cmd, true);
		if (ret)
			goto failed_on;
	}
	if (disable_dsc) {
		/* The bonded DSI1 transfer triggers the same packet on both links. */
		struct mipi_dsi_multi_context command = { .dsi = ctx->dsi[1] };

		mipi_dsi_compression_mode_ext_multi(&command, false,
						   MIPI_DSI_COMPRESSION_DSC, 0);
		ret = command.accum_err;
		if (ret) {
			dev_err(&ctx->dsi[0]->dev, "O82 standard DSC disable transfer failed: %d\n", ret);
			goto failed_on;
		}
		dev_info(&ctx->dsi[0]->dev, "O82 standard DSC disable transfer completed\n");
		if (stock_receiver)
			dev_info(&ctx->dsi[0]->dev, "O82 raw trial used fitted ON sequence and PPS\n");
	}
	if (ctx->connector->abm_level_property) {
		ret = o82_apply_abm(ctx, ctx->connector->state->abm_level);
		if (ret)
			goto failed_on;
		mutex_lock(&ctx->abm_lock);
		ctx->applied_abm_level = ctx->connector->state->abm_level;
		ctx->requested_abm_level = ctx->applied_abm_level;
		ctx->abm_valid = true;
		mutex_unlock(&ctx->abm_lock);
	}
	o82_readback(ctx, false);
	o82_read_compression_status(ctx);
	o82_read_receiver_pixel_format(ctx, mode);
	ctx->raw_active = raw;
	ctx->prepared = true;
	return 0;

failed_on:
	dev_err(&ctx->dsi[0]->dev, "O82 prepare ON failed: result=%d\n", ret);
	o82_off(ctx);
	o82_power_off(ctx);
	return ret;
rollback_supplies:
	o82_power_off(ctx);
	return ret;
}

static int o82_prepare(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	int ret;

	mutex_lock(&ctx->lock);
	ret = o82_prepare_locked(panel);
	mutex_unlock(&ctx->lock);
	return ret;
}

static void o82_cancel_first_frame(struct o82_panel *ctx)
{
	if (ctx->first_frame_initialized) {
		drm_vblank_work_cancel_sync(&ctx->first_frame_work);
		ctx->first_frame_initialized = false;
		ctx->first_frame_crtc = NULL;
	}
}

static void o82_first_frame(struct kthread_work *work)
{
	struct drm_vblank_work *vblank_work = to_drm_vblank_work(work);
	struct o82_panel *ctx = container_of(vblank_work, struct o82_panel, first_frame_work);
	const struct o82_command normal_pixels[] = {
		{ .type = 0x15, .downstream_flags = BIT(6), .len = 2, .data = (const u8[]) { 0xff, 0x10 } },
		{ .type = 0x39, .len = 2, .data = (const u8[]) { 0x13, 0x00 } },
	};
	const struct o82_command dimming_on[] = {
		{ .type = 0x39, .downstream_flags = BIT(6), .len = 2, .data = (const u8[]) { 0xff, 0x27 } },
		{ .type = 0x39, .downstream_flags = BIT(6), .len = 2, .data = (const u8[]) { 0xd1, 0x28 } },
		{ .type = 0x15, .downstream_flags = BIT(6), .len = 2, .data = (const u8[]) { 0xff, 0x10 } },
		{ .type = 0x15, .len = 2, .data = (const u8[]) { 0x53, 0x2c } },
	};
	const char *stage = "prepared";
	int i = -1, ret, blank_ret, brightness;

	dev_info(&ctx->dsi[0]->dev,
		 "O82 first-frame boundary: target=%llu current=%llu\n",
		 (unsigned long long)ctx->first_frame_target,
		 (unsigned long long)drm_crtc_vblank_count(ctx->first_frame_crtc));
	if (!ctx->prepared) {
		ret = -EINVAL;
		goto failed;
	}
	/* OEM starts DPU timing before its four HS TP-FPS updates. */
	stage = "timing-switch";
	if (o82_use_on_batches(ctx)) {
		struct mipi_dsi_msg msgs[4] = { };

		if (ctx->active->switch_count != ARRAY_SIZE(msgs)) {
			ret = -EINVAL;
			goto failed;
		}
		for (i = 0; i < ARRAY_SIZE(msgs); i++) {
			const struct o82_command *cmd = &ctx->active->switch_commands[i];

			if (cmd->delay_ms || cmd->downstream_flags != (i == 3 ? 0 : BIT(6))) {
				ret = -EINVAL;
				goto failed;
			}
			msgs[i].channel = cmd->channel;
			msgs[i].type = cmd->type;
			msgs[i].tx_len = cmd->len;
			msgs[i].tx_buf = cmd->data;
		}
		i = -1;
		ret = qcom_uke_dsi_tp_fps_batch(ctx->dsi[0], msgs);
		if (ret)
			goto failed;
	} else {
		for (i = 0; i < ctx->active->switch_count; i++) {
			ret = o82_send(ctx, &ctx->active->switch_commands[i], false);
			if (ret)
				goto failed;
		}
	}
	i = -1;
	stage = "normal-pixels";
	if (ctx->initial_120hz_only ||
	    (ctx->oem_refresh_modes && ctx->profiles == o82_42_02_0b_profiles)) {
		i = -1;
		ret = o82_lp_batch(ctx, normal_pixels, ARRAY_SIZE(normal_pixels));
		if (ret)
			goto failed;
	} else {
		for (i = 0; i < ARRAY_SIZE(normal_pixels); i++) {
			ret = o82_send(ctx, &normal_pixels[i], true);
			if (ret)
				goto failed;
		}
	}
	dev_info(&ctx->dsi[0]->dev, "O82 first-frame normal-pixels complete\n");
	if (ctx->initial_120hz_only ||
	    (ctx->oem_refresh_modes && ctx->profiles == o82_42_02_0b_profiles)) {
		/* Installed OEM uses a separate four-packet LP dimming group. */
		stage = "dimming-on";
		i = -1;
		ret = o82_lp_batch(ctx, dimming_on, ARRAY_SIZE(dimming_on));
		if (ret)
			goto failed;
		dev_info(&ctx->dsi[0]->dev, "O82 first-frame dimming-on complete\n");
	}
	/* Keep the LCD dark until both links leave the initialization state. */
	stage = "esd-before-light";
	ret = o82_esd_before_light(ctx);
	if (ret)
		goto failed;
	stage = "backlight";
	ret = ktz8866_uke_panel_power(ctx->backlight, true);
	if (ret)
		goto failed;
	brightness = backlight_get_brightness(ctx->backlight);
	/* A deliberately black first frame still completes panel/touch restoration. */
	if (brightness < 0) {
		ret = brightness;
		goto failed;
	}
	dev_info(&ctx->dsi[0]->dev,
		 "O82 first-frame checked backlight: brightness=%d result=0\n", brightness);
	stage = "esd-handoff";
	ret = o82_abm_first_frame_complete(ctx);
	if (ret)
		goto failed;
	return;

failed:
	o82_touch_state(ctx, false, false);
	blank_ret = backlight_disable(ctx->backlight);
	o82_set_charge_screen(ctx, UKE_O82_CHARGE_SCREEN_UNKNOWN);
	dev_err(&ctx->dsi[0]->dev,
		"O82 first-frame restoration failed: stage=%s command=%d result=%d blank_result=%d\n",
		stage, i, ret, blank_ret);
}

static int o82_enable_locked(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	struct drm_crtc *crtc;
	int ret;

	if (ctx->removing)
		return -ESHUTDOWN;
	if (!ctx->prepared || !ctx->backlight || !ctx->connector ||
	    !ctx->connector->state || !ctx->connector->state->crtc)
		return -EINVAL;
	if (ctx->first_frame_initialized)
		return -EBUSY;
	crtc = ctx->connector->state->crtc;
	/* MSM kicks off after panel enable, so the first-frame gate must not block. */
	ctx->first_frame_crtc = crtc;
	ctx->first_frame_target = drm_crtc_vblank_count(crtc) + 1;
	drm_vblank_work_init(&ctx->first_frame_work, crtc, o82_first_frame);
	ctx->first_frame_initialized = true;
	dev_info(&ctx->dsi[0]->dev, "O82 first-frame arm: target=%llu\n",
		 (unsigned long long)ctx->first_frame_target);
	ret = drm_vblank_work_schedule(&ctx->first_frame_work,
				       ctx->first_frame_target, true);
	if (ret <= 0) {
		o82_cancel_first_frame(ctx);
		ret = ret < 0 ? ret : -EIO;
		dev_err(&ctx->dsi[0]->dev, "O82 first-frame schedule refused: %d\n",
			ret);
		return ret;
	}
	return 0;
}

static int o82_enable(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	int ret;

	mutex_lock(&ctx->lock);
	ret = o82_enable_locked(panel);
	if (!ret)
		o82_ambient_start(ctx);
	mutex_unlock(&ctx->lock);
	return ret;
}

static void o82_disable_locked(struct o82_panel *ctx)
{
	int ret;

	o82_ambient_stop(ctx);
	o82_cancel_first_frame(ctx);
	o82_esd_disarm(ctx, false);
	o82_touch_state(ctx, false, false);
	ctx->bark_blank = false;
	if (ctx->prepared && !ctx->removing && !READ_ONCE(ctx->esd_fault) &&
	    !atomic64_read(&ctx->bark_request) && !backlight_is_blank(ctx->backlight)) {
		ret = ktz8866_uke_panel_power(ctx->backlight, false);
		if (ret) {
			dev_warn(&ctx->dsi[0]->dev, "O82 ramp failed: %d\n", ret);
			ret = backlight_disable(ctx->backlight);
		}
	} else {
		ret = backlight_disable(ctx->backlight);
	}
	o82_set_charge_screen(ctx, ret ? UKE_O82_CHARGE_SCREEN_UNKNOWN :
					 UKE_O82_CHARGE_SCREEN_BLANK);
	if (ret)
		dev_err(&ctx->dsi[0]->dev, "O82 backlight blank failed: %d\n", ret);
}

static int o82_disable(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);

	mutex_lock(&ctx->lock);
	o82_disable_locked(ctx);
	mutex_unlock(&ctx->lock);
	return 0;
}

static int o82_unprepare(struct drm_panel *panel)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	bool retain = false;
	int ret = 0, power_ret;

	mutex_lock(&ctx->lock);
	o82_disable_locked(ctx);
	if (ctx->gesture_retained && !ctx->removing)
		goto out;
	if (!ctx->prepared && !ctx->enabled_supplies && !ctx->loaded_supplies)
		goto out;
	/* Uke TDDI handles early blank before the DCS OFF sequence. */
	if (ctx->prepared && !ctx->removing && !READ_ONCE(ctx->esd_fault) &&
	    !atomic64_read(&ctx->bark_request) &&
	    ctx->enabled_supplies == GENMASK(ARRAY_SIZE(ctx->supplies) - 1, 0))
		retain = o82_touch_gesture(ctx, UKE_O82_TOUCH_RETAIN) == NOTIFY_STOP;
	ret = ctx->prepared ? o82_off(ctx) : 0;
	if (!ret && retain) {
		ctx->gesture_retained = true;
		ctx->prepared = false;
		goto out;
	}
	power_ret = o82_power_off(ctx);
	ctx->prepared = false;
	ret = ret ? ret : power_ret;
out:
	mutex_unlock(&ctx->lock);
	return ret;
}

/* The DTDs describe logical render modes on the full panel. */
static void o82_render_mode_dtd(u8 *dtd, const struct drm_display_mode *mode)
{
	unsigned int hblank = mode->htotal - mode->hdisplay;
	unsigned int vblank = mode->vtotal - mode->vdisplay;
	unsigned int hfront = mode->hsync_start - mode->hdisplay;
	unsigned int vfront = mode->vsync_start - mode->vdisplay;
	unsigned int hsync = mode->hsync_end - mode->hsync_start;
	unsigned int vsync = mode->vsync_end - mode->vsync_start;

	memset(dtd, 0, 18);
	put_unaligned_le16(mode->clock / 10, dtd);
	dtd[2] = mode->hdisplay;
	dtd[3] = hblank;
	dtd[4] = ((mode->hdisplay >> 8) << 4) | (hblank >> 8);
	dtd[5] = mode->vdisplay;
	dtd[6] = vblank;
	dtd[7] = ((mode->vdisplay >> 8) << 4) | (vblank >> 8);
	dtd[8] = hfront;
	dtd[9] = hsync;
	dtd[10] = ((vfront & 0xf) << 4) | (vsync & 0xf);
	dtd[11] = ((hfront >> 8) << 6) | ((hsync >> 8) << 4) |
		  ((vfront >> 4) << 2) | (vsync >> 4);
	dtd[12] = 237;
	dtd[13] = 158;
	dtd[17] = 0x18 | ((mode->flags & DRM_MODE_FLAG_PHSYNC) ? 2 : 0) |
		  ((mode->flags & DRM_MODE_FLAG_PVSYNC) ? 4 : 0);
}

#define O82_RENDER_SIZE_COUNT ARRAY_SIZE(qcom_uke_o82_render_sizes)
#define O82_RENDER_RATE_COUNT ARRAY_SIZE(qcom_uke_o82_native_modes)
#define O82_PRE_HD_FITTED_EDID_SIZE (O82_HDR_EDID_SIZE + 2 * EDID_LENGTH)
#define O82_FITTED_EDID_SIZE (O82_HDR_EDID_SIZE + O82_RENDER_SIZE_COUNT * EDID_LENGTH)

static void o82_edid_checksum(u8 *block)
{
	unsigned int i, sum = 0;

	for (i = 0; i < EDID_LENGTH - 1; i++)
		sum += block[i];
	block[EDID_LENGTH - 1] = -sum;
}

static const u8 *o82_icc_tag(const struct firmware *icc, u32 kind,
			     u32 type, unsigned int values)
{
	const u8 *result = NULL;
	unsigned int i, count;

	/* The fitted ICC firmware reader already bounds and validates the table. */
	count = get_unaligned_be32(icc->data + O82_ICC_TAG_COUNT);
	for (i = 0; i < count; i++) {
		const u8 *tag = icc->data + O82_ICC_TAGS + i * O82_ICC_TAG_SIZE;
		u32 offset = get_unaligned_be32(tag + 4);

		if (get_unaligned_be32(tag) != kind)
			continue;
		if (result || get_unaligned_be32(tag + 8) < 8 + values * 4 ||
		    get_unaligned_be32(icc->data + offset) != type)
			return NULL;
		result = icc->data + offset + 8;
	}
	return result;
}

static bool o82_factory_p3_xy(struct o82_panel *ctx, u16 xy[8])
{
	/* ICC s15Fixed16 D65-to-D50 Bradford chad, and its inverse. */
	static const s32 chad_d65[] = {
		68674, 1502, -3291, 1939, 64912, -1119, -606, 988, 49262,
	};
	static const s32 inverse[3][3] = {
		{ 62621, -1512, 4149 }, { -1857, 66188, 1379 }, { 808, -1346, 87210 },
	};
	static const u32 tags[] = {
		O82_ICC_FOURCC('r', 'X', 'Y', 'Z'),
		O82_ICC_FOURCC('g', 'X', 'Y', 'Z'),
		O82_ICC_FOURCC('b', 'X', 'Y', 'Z'),
		O82_ICC_FOURCC('w', 't', 'p', 't'),
	};
	static const u16 display_p3[] = { 696, 328, 271, 707, 154, 61, 320, 337 };
	const struct firmware *icc;
	const u8 *data;
	unsigned int i, row, col;

	guard(mutex)(&ctx->factory_icc_lock);
	if (o82_factory_icc_get(&ctx->dsi[0]->dev, ctx, O82_FACTORY_ICC_P3_D65))
		return false;
	icc = ctx->factory_icc[O82_FACTORY_ICC_P3_D65].firmware;
	data = o82_icc_tag(icc, O82_ICC_FOURCC('c', 'h', 'a', 'd'),
			   O82_ICC_FOURCC('s', 'f', '3', '2'), 9);
	if (!data)
		return false;
	for (i = 0; i < ARRAY_SIZE(chad_d65); i++)
		if ((s32)get_unaligned_be32(data + 4 * i) != chad_d65[i])
			return false;

	for (i = 0; i < ARRAY_SIZE(tags); i++) {
		s64 xyz[3] = {};
		s64 total;

		data = o82_icc_tag(icc, tags[i], O82_ICC_FOURCC('X', 'Y', 'Z', ' '), 3);
		if (!data)
			return false;
		for (row = 0; row < ARRAY_SIZE(xyz); row++)
			for (col = 0; col < ARRAY_SIZE(xyz); col++)
				xyz[row] += (s64)inverse[row][col] *
					    (s32)get_unaligned_be32(data + 4 * col);
		total = xyz[0] + xyz[1] + xyz[2];
		if (xyz[0] < 0 || xyz[1] < 0 || total <= 0)
			return false;
		for (row = 0; row < 2; row++) {
			s64 value = div64_s64(xyz[row] * 1024 + total / 2, total);

			if (value != display_p3[2 * i + row])
				return false;
			xy[2 * i + row] = value;
		}
	}
	return true;
}

static void o82_edid_factory_p3(struct o82_panel *ctx, u8 *bytes)
{
	u16 xy[8];
	unsigned int i;

	if (!o82_factory_p3_xy(ctx, xy))
		return;

	bytes[25] = 0;
	bytes[26] = 0;
	for (i = 0; i < ARRAY_SIZE(xy); i++) {
		bytes[27 + i] = xy[i] >> 2;
		bytes[25 + i / 4] |= (xy[i] & 3) << (6 - 2 * (i % 4));
	}
}

static int o82_add_render_modes(struct o82_panel *ctx,
				struct drm_connector *connector)
{
	struct drm_display_mode *modes[O82_RENDER_SIZE_COUNT * O82_RENDER_RATE_COUNT] = {};
	const struct drm_property_blob *blob = connector->edid_blob_ptr;
	u8 bytes[O82_FITTED_EDID_SIZE] = {};
	const struct drm_edid *edid;
	unsigned int size, timing, count = 0;
	int ret;

	/* Every synthetic rate must still have its exact physical panel mode. */
	BUILD_BUG_ON(ARRAY_SIZE(o82_modes) != O82_RENDER_RATE_COUNT);
	BUILD_BUG_ON(72 + O82_RENDER_SIZE_COUNT * 18 > EDID_LENGTH - 2);
	BUILD_BUG_ON(4 + (O82_RENDER_RATE_COUNT - 1) * 18 > EDID_LENGTH - 1);
	for (timing = 0; timing < O82_RENDER_RATE_COUNT; timing++)
		if (!drm_mode_equal(&o82_modes[timing].mode,
				    &qcom_uke_o82_native_modes[timing]))
			return 0;

	o82_color_make_edid(bytes, O82_COLOR_SRGB, 0);
	if (blob) {
		/* Preserve the O82 base and color extensions, including Display P3. */
		if ((blob->length != O82_HDR_EDID_SIZE &&
		     blob->length != O82_PRE_HD_FITTED_EDID_SIZE &&
		     blob->length != sizeof(bytes)) || memcmp(blob->data, bytes, 12))
			return 0;
		memcpy(bytes, blob->data, O82_HDR_EDID_SIZE);
	}

	o82_edid_factory_p3(ctx, bytes);
	bytes[126] = sizeof(bytes) / EDID_LENGTH - 1;
	for (size = 0; size < O82_RENDER_SIZE_COUNT; size++) {
		u8 *cta = bytes + O82_HDR_EDID_SIZE + size * EDID_LENGTH;
		unsigned int dtd_offset = 4;

		cta[0] = 0x02;
		cta[1] = 0x03;
		cta[2] = dtd_offset;
		for (timing = 0; timing < O82_RENDER_RATE_COUNT; timing++) {
			struct drm_display_mode mode;
			u8 *dtd;

			qcom_uke_o82_make_render_mode(&mode, size, timing);
			if (qcom_uke_o82_native_modes[timing].vtotal == 4620) {
				dtd = bytes + 72 + size * 18;
			} else {
				dtd = cta + dtd_offset;
				dtd_offset += 18;
			}
			o82_render_mode_dtd(dtd, &mode);
			modes[count] = drm_mode_duplicate(connector->dev, &mode);
			if (!modes[count])
				goto out;
			count++;
		}
		o82_edid_checksum(cta);
	}
	o82_edid_checksum(bytes);
	edid = drm_edid_alloc(bytes, sizeof(bytes));
	if (!edid)
		goto out;
	{
		/* A synthesized EDID knows nothing about the temporary DSI lease. */
		bool reserved = connector->display_info.non_desktop;

		ret = drm_edid_connector_update(connector, edid);
		if (reserved) {
			connector->display_info.non_desktop = true;
			drm_object_property_set_value(&connector->base,
				connector->dev->mode_config.non_desktop_property, 1);
		}
	}
	drm_edid_free(edid);
	if (ret)
		goto out;

	for (timing = 0; timing < count; timing++)
		drm_mode_probed_add(connector, modes[timing]);
	return count;

out:
	while (count)
		drm_mode_destroy(connector->dev, modes[--count]);
	return 0;
}

static int o82_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);
	int preferred_refresh = 60;
	int i, count = 0;

	if (ctx->initial_120hz_only)
		preferred_refresh = 120;
	/* Start the fitted OEM profile in the same mode as the greeter. */
	else if (ctx->oem_refresh_modes && ctx->profiles == o82_42_02_0b_profiles)
		preferred_refresh = 144;

	WRITE_ONCE(ctx->connector, connector);
	for (i = 0; i < ARRAY_SIZE(o82_modes); i++) {
		struct drm_display_mode *mode;
		if (ctx->initial_60hz_only && drm_mode_vrefresh(&o82_modes[i].mode) != 60)
			continue;
		if (ctx->initial_120hz_only && drm_mode_vrefresh(&o82_modes[i].mode) != 120)
			continue;
		mode = drm_mode_duplicate(connector->dev, &o82_modes[i].mode);
		if (!mode)
			return -ENOMEM;
		drm_mode_set_name(mode);
		mode->type = DRM_MODE_TYPE_DRIVER;
		if (drm_mode_vrefresh(mode) == preferred_refresh)
			mode->type |= DRM_MODE_TYPE_PREFERRED;
		drm_mode_probed_add(connector, mode);
		count++;
	}
	if (qcom_uke_o82_fit_panel(panel->dev->of_node))
		count += o82_add_render_modes(ctx, connector);
	connector->display_info.bpc = 10;
	connector->display_info.width_mm = 237;
	connector->display_info.height_mm = 158;
	qcom_uke_dsi_update_vrr(ctx->dsi[0], connector);
	return count;
}

static bool o82_dfps_check_locked(struct o82_panel *ctx,
		const struct drm_display_mode *old, const struct drm_display_mode *new_mode)
{
	int old_group = qcom_uke_o82_mode_group(old);

	return qcom_uke_o82_live_change(old, new_mode) &&
		ctx->oem_refresh_modes &&
		(ctx->profiles == o82_42_02_0b_profiles ||
		 ctx->profiles == o82_36_02_0a_profiles) &&
		ctx->active == &ctx->profiles[old_group] && ctx->prepared &&
		!ctx->removing && (atomic64_read(&ctx->touch_state) & 1);
}

static bool o82_dfps_check(struct drm_panel *panel,
		const struct drm_display_mode *old, const struct drm_display_mode *new_mode)
{
	struct o82_panel *ctx;
	bool ready;

	if (!panel)
		return false;
	ctx = container_of(panel, struct o82_panel, panel);
	mutex_lock(&ctx->lock);
	ready = o82_dfps_check_locked(ctx, old, new_mode);
	mutex_unlock(&ctx->lock);
	return ready;
}

static int o82_dfps_apply(struct drm_panel *panel,
		const struct drm_display_mode *old, const struct drm_display_mode *new_mode,
		bool before)
{
	static const u8 pen_clear[3][2] = { { 0xff, 0x10 }, { 0xfb, 0x01 }, { 0xb2, 0x80 } };
	struct o82_panel *ctx;
	const struct o82_profile *target;
	struct mipi_dsi_msg msgs[4] = { };
	int i, ret = -EAGAIN;

	if (!panel)
		return -EINVAL;
	ctx = container_of(panel, struct o82_panel, panel);
	mutex_lock(&ctx->lock);
	if (!o82_dfps_check_locked(ctx, old, new_mode))
		goto out;
	if (before) {
		ret = 0;
		/* OEM clears the 60 Hz pen setting before entering another timing group. */
		if (drm_mode_vrefresh(old) == 60 && drm_mode_vrefresh(new_mode) != 120) {
			for (i = 0; i < ARRAY_SIZE(pen_clear); i++)
				msgs[i] = (struct mipi_dsi_msg) {
					.type = MIPI_DSI_DCS_LONG_WRITE,
					.tx_len = sizeof(pen_clear[i]), .tx_buf = pen_clear[i],
				};
			ret = qcom_uke_dsi_pen_clear_batch(ctx->dsi[0], msgs);
		}
		goto out;
	}
	target = &ctx->profiles[qcom_uke_o82_mode_group(new_mode)];
	if (target->switch_count != ARRAY_SIZE(msgs)) {
		ret = -EINVAL;
		goto out;
	}
	for (i = 0; i < ARRAY_SIZE(msgs); i++) {
		const struct o82_command *cmd = &target->switch_commands[i];

		if (cmd->delay_ms || cmd->downstream_flags != (i == 3 ? 0 : BIT(6))) {
			ret = -EINVAL;
			goto out;
		}
		msgs[i] = (struct mipi_dsi_msg) {
			.channel = cmd->channel, .type = cmd->type,
			.tx_len = cmd->len, .tx_buf = cmd->data,
		};
	}
	/* OEM sends this group after every video timing kickoff, including VFP-only changes. */
	ret = qcom_uke_dsi_tp_fps_batch(ctx->dsi[0], msgs);
	if (!ret)
		ctx->active = target;
out:
	mutex_unlock(&ctx->lock);
	return ret;
}

static const struct qcom_uke_o82_dfps_ops o82_dfps_ops = {
	.check = o82_dfps_check,
	.apply = o82_dfps_apply,
};

static const struct drm_panel_funcs o82_funcs = {
	.prepare = o82_prepare,
	.enable = o82_enable,
	.disable = o82_disable,
	.unprepare = o82_unprepare,
	.get_modes = o82_get_modes,
};

/*
 * The O82 touch controller follows display cadence. Ask for one normal
 * scanout of the existing image to obtain a second independent matrix.
 * Do not synthesize an input event, change the floor or force a modeset.
 */
static bool o82_touch_frame_due(const struct drm_crtc_state *state, u32 mask,
				u64 interval, u64 age)
{
	unsigned int hz;
	u64 period;

	if (!state->active || !state->vrr_enabled || state->connector_mask != mask ||
	    !qcom_uke_o82_mode(&state->adjusted_mode))
		return false;
	hz = drm_mode_vrefresh(&state->adjusted_mode);
	if (hz <= 30 || hz > 144)
		return false;
	period = DIV_ROUND_UP_ULL(NSEC_PER_SEC, hz);
	return interval > period && age < period;
}

static void o82_touch_frame_work(struct work_struct *work)
{
	struct o82_panel *ctx = container_of(work, struct o82_panel, touch_frame_work);
	struct drm_modeset_acquire_ctx locks;
	struct drm_connector_state *output;
	struct drm_crtc_state *crtc;
	struct drm_atomic_commit *state;
	struct drm_connector *connector;
	u64 generation, interval, stamp;
	int ret = 0;

	spin_lock(&ctx->touch_frame_lock);
	generation = ctx->touch_frame_generation;
	stamp = ctx->touch_frame_stamp;
	interval = ctx->touch_frame_interval;
	spin_unlock(&ctx->touch_frame_lock);
	mutex_lock(&ctx->lock);
	connector = READ_ONCE(ctx->connector);
	if (ctx->removing || !ctx->prepared || !connector || ctx->gesture_retained ||
	    ctx->bark_blank || READ_ONCE(ctx->esd_fault) ||
	    generation != atomic64_read(&ctx->touch_state) || !(generation & 1)) {
		mutex_unlock(&ctx->lock);
		return;
	}
	drm_connector_get(connector);
	mutex_unlock(&ctx->lock);

	state = drm_atomic_commit_alloc(connector->dev);
	if (!state)
		goto put;
	drm_modeset_acquire_init(&locks, 0);
	state->acquire_ctx = &locks;
	state->allow_modeset = false;
	output = drm_atomic_get_connector_state(state, connector);
	if (IS_ERR(output)) {
		ret = PTR_ERR(output);
		goto out;
	}
	if (!output->crtc)
		goto out;
	crtc = drm_atomic_get_crtc_state(state, output->crtc);
	if (IS_ERR(crtc)) {
		ret = PTR_ERR(crtc);
		goto out;
	}
	if (generation == atomic64_read(&ctx->touch_state) &&
	    !READ_ONCE(ctx->removing) && !READ_ONCE(ctx->esd_fault) &&
	    !READ_ONCE(ctx->bark_blank) &&
	    o82_touch_frame_due(crtc, drm_connector_mask(connector), interval,
				ktime_get_ns() - stamp))
		ret = drm_atomic_nonblocking_commit(state);
out:
	/* A concurrent commit already supplies a frame. Never queue a retry. */
	if (ret == -EDEADLK) {
		drm_atomic_commit_clear(state);
		ret = drm_modeset_backoff(&locks);
	}
	drm_atomic_commit_put(state);
	drm_modeset_drop_locks(&locks);
	drm_modeset_acquire_fini(&locks);
put:
	drm_connector_put(connector);
}

void uke_o82_touch_frame(struct drm_panel *panel, u64 stamp, u64 interval)
{
	struct o82_panel *ctx;
	u64 generation;

	if (!panel || panel->funcs != &o82_funcs)
		return;
	ctx = container_of(panel, struct o82_panel, panel);
	generation = atomic64_read(&ctx->touch_state);
	if (!(generation & 1) || READ_ONCE(ctx->removing))
		return;
	spin_lock(&ctx->touch_frame_lock);
	ctx->touch_frame_stamp = stamp;
	ctx->touch_frame_interval = interval;
	ctx->touch_frame_generation = generation;
	spin_unlock(&ctx->touch_frame_lock);
	queue_work(system_highpri_wq, &ctx->touch_frame_work);
}
EXPORT_SYMBOL_GPL(uke_o82_touch_frame);

int uke_o82_touch_register(struct drm_panel *panel, struct notifier_block *nb)
{
	struct o82_panel *ctx;
	u64 state;
	int ret;

	if (!panel || panel->funcs != &o82_funcs || !nb || !nb->notifier_call)
		return -EINVAL;
	ctx = container_of(panel, struct o82_panel, panel);
	mutex_lock(&ctx->touch_lock);
	ret = blocking_notifier_chain_register(&ctx->touch_notifiers, nb);
	if (!ret) {
		state = (u64)atomic64_read(&ctx->touch_state);
		nb->notifier_call(nb, 0, &state);
	}
	mutex_unlock(&ctx->touch_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(uke_o82_touch_register);

void uke_o82_touch_unregister(struct drm_panel *panel, struct notifier_block *nb)
{
	struct o82_panel *ctx = container_of(panel, struct o82_panel, panel);

	mutex_lock(&ctx->touch_lock);
	blocking_notifier_chain_unregister(&ctx->touch_notifiers, nb);
	mutex_unlock(&ctx->touch_lock);
}
EXPORT_SYMBOL_GPL(uke_o82_touch_unregister);

static ssize_t touch_reset_state_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct o82_panel *ctx = dev_get_drvdata(dev);
	u64 state = (u64)atomic64_read(&ctx->touch_state);

	return sysfs_emit(buf, "%llu %u\n", state >> 1, (unsigned int)(state & 1));
}
static DEVICE_ATTR_RO(touch_reset_state);

static ssize_t panel_health_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct o82_panel *ctx = dev_get_drvdata(dev);
	ssize_t len;

	mutex_lock(&ctx->lock);
	mutex_lock(&ctx->abm_lock);
	mutex_lock(&ctx->esd_lock);
	len = sysfs_emit(buf,
			 "schema=1 prepared=%u ready=%u epoch=%u armed=%u fault=%u "
			 "line0=%llu line1=%llu read_errors=%llu reports=%llu "
			 "blocked=%llu recovered=%llu requested=%u applied=%u valid=%u "
			 "changes=%llu errors=%llu restore_errors=%llu\n",
			 ctx->prepared, (unsigned int)(atomic64_read(&ctx->touch_state) & 1),
			 ctx->esd_epoch, ctx->esd_armed, ctx->esd_fault,
			 ctx->esd_events[0], ctx->esd_events[1], ctx->esd_errors, ctx->esd_reports,
			 ctx->esd_blocked, ctx->esd_recovered, ctx->requested_abm_level,
			 ctx->applied_abm_level, ctx->prepared && ctx->abm_valid,
			 ctx->abm_changes, ctx->abm_errors, ctx->abm_restore_errors);
	mutex_unlock(&ctx->esd_lock);
	mutex_unlock(&ctx->abm_lock);
	mutex_unlock(&ctx->lock);
	return len;
}
static DEVICE_ATTR_ADMIN_RO(panel_health);

static struct attribute *o82_attrs[] = {
	&dev_attr_panel_health.attr,
	&dev_attr_touch_reset_state.attr,
	&dev_attr_factory_color_profile.attr,
	&dev_attr_factory_color_profile_p3_d65.attr,
	NULL,
};
static const struct bin_attribute *const o82_bin_attrs[] = {
	&bin_attr_factory_icc,
	&bin_attr_factory_icc_p3_d65,
	NULL,
};
static const struct attribute_group o82_group = {
	.attrs = o82_attrs,
	.bin_attrs = o82_bin_attrs,
};
static const struct attribute_group *o82_groups[] = {
	&o82_group,
	NULL,
};

static int o82_probe(struct mipi_dsi_device *dsi)
{
	static const char * const supply_names[] = { "vddio", "vsp", "vsn" };
	static const int supply_voltages[] = { 1900000, 5800000, 5800000 };
	struct device *dev = &dsi->dev;
	struct device_node *node;
	struct mipi_dsi_host *host;
	struct o82_panel *ctx;
	const struct mipi_dsi_device_info info = { .type = "o82-secondary", .channel = 0 };
	int i, ret;

	ctx = devm_drm_panel_alloc(dev, struct o82_panel, panel, &o82_funcs,
				 DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);
	mutex_init(&ctx->lock);
	mutex_init(&ctx->esd_lock);
	mutex_init(&ctx->factory_icc_lock);
	o82_ambient_init(ctx);
	mutex_init(&ctx->abm_lock);
	mutex_init(&ctx->touch_lock);
	BLOCKING_INIT_NOTIFIER_HEAD(&ctx->touch_notifiers);
	atomic64_set(&ctx->touch_state, 0);
	spin_lock_init(&ctx->touch_frame_lock);
	INIT_WORK(&ctx->touch_frame_work, o82_touch_frame_work);
	ctx->dsi[0] = dsi;
	ctx->charge_screen = o82_is_charge_screen(dev->of_node);
	ctx->profiles = of_device_get_match_data(dev);
	if (!ctx->profiles)
		return -EINVAL;
	ctx->active = &ctx->profiles[0];
	ret = o82_read_initial_mode(ctx, dev->of_node);
	if (ret)
		return dev_err_probe(dev, ret, "Invalid initial panel mode profile\n");
	for (i = 0; i < ARRAY_SIZE(supply_names); i++) {
		ctx->supplies[i] = devm_regulator_get(dev, supply_names[i]);
		if (IS_ERR(ctx->supplies[i]))
			return dev_err_probe(dev, PTR_ERR(ctx->supplies[i]), "Missing panel supply\n");
		ret = regulator_set_voltage(ctx->supplies[i], supply_voltages[i], supply_voltages[i]);
		if (ret)
			return dev_err_probe(dev, ret, "Cannot set stock panel voltage\n");
	}
	ctx->reset = devm_gpiod_get(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(ctx->reset))
		return dev_err_probe(dev, PTR_ERR(ctx->reset), "Missing reset GPIO\n");
	ret = o82_esd_init(dev, ctx);
	if (ret)
		return dev_err_probe(dev, ret, "Cannot initialize O82 ESD inputs\n");
	node = of_graph_get_remote_node(dev->of_node, 1, -1);
	if (!node)
		return -ENODEV;
	host = of_find_mipi_dsi_host_by_node(node);
	of_node_put(node);
	if (!host)
		return -EPROBE_DEFER;
	ctx->dsi[1] = mipi_dsi_device_register_full(host, &info);
	if (IS_ERR(ctx->dsi[1]))
		return PTR_ERR(ctx->dsi[1]);
	ctx->dsc.dsc_version_major = 1;
	ctx->dsc.dsc_version_minor = 1;
	ctx->dsc.slice_width = 800;
	ctx->dsc.slice_height = 24;
	ctx->dsc.slice_count = 2;
	ctx->dsc.bits_per_component = 10;
	ctx->dsc.bits_per_pixel = 8 << 4;
	ctx->dsc.block_pred_enable = true;
	ctx->backlight = devm_of_find_backlight(dev);
	if (IS_ERR(ctx->backlight)) {
		ret = PTR_ERR(ctx->backlight);
		goto unregister_secondary;
	}
	if (!ctx->backlight) {
		ret = -ENODEV;
		goto unregister_secondary;
	}
	/* DSI attachment can bind MSM and replace the lit firmware scanout. */
	ret = backlight_disable(ctx->backlight);
	if (ret)
		goto unregister_secondary;
	mipi_dsi_set_drvdata(dsi, ctx);
	ctx->panel.prepare_prev_first = true;
	drm_panel_add(&ctx->panel);
	for (i = 0; i < ARRAY_SIZE(ctx->dsi); i++) {
		ctx->dsi[i]->lanes = 4;
		/* OEM 30-bpp input retains RGB101010 on the DSC-capable wide bus. */
		ctx->dsi[i]->format = MIPI_DSI_FMT_RGB101010;
		/* O82 OEM does not force the clock lane to remain in HS. */
		ctx->dsi[i]->mode_flags = MIPI_DSI_MODE_VIDEO |
			MIPI_DSI_CLOCK_NON_CONTINUOUS | MIPI_DSI_MODE_LPM;
		ctx->dsi[i]->dsc = &ctx->dsc;
		ret = mipi_dsi_attach(ctx->dsi[i]);
		if (ret)
			goto detach_attached;
	}
	ret = qcom_uke_dsi_abm_register(dsi, &ctx->panel, o82_abm_update);
	if (ret)
		goto detach_attached;
	if (ctx->oem_refresh_modes) {
		ret = qcom_uke_dsi_dfps_register(dsi, &ctx->panel, &o82_dfps_ops);
		if (ret)
			goto detach_attached;
	}
	INIT_WORK(&ctx->bark_work, o82_bark_work);
	ctx->bark_notifier.notifier_call = o82_bark_changed;
	ret = uke_o82_bark_register(&ctx->bark_notifier);
	if (ret)
		dev_warn(dev, "O82 early blank notifier unavailable: %d\n", ret);
	else
		ctx->bark_registered = true;
	return 0;

detach_attached:
	o82_begin_remove(ctx);
	qcom_uke_dsi_abm_register(dsi, &ctx->panel, NULL);
	while (--i >= 0)
		mipi_dsi_detach(ctx->dsi[i]);
	drm_panel_remove(&ctx->panel);
unregister_secondary:
	mipi_dsi_device_unregister(ctx->dsi[1]);
	return ret;
}

static void o82_remove(struct mipi_dsi_device *dsi)
{
	struct o82_panel *ctx = mipi_dsi_get_drvdata(dsi);

	qcom_uke_dsi_abm_register(dsi, &ctx->panel, NULL);
	if (ctx->oem_refresh_modes)
		qcom_uke_dsi_dfps_register(dsi, &ctx->panel, NULL);
	o82_begin_remove(ctx);
	drm_panel_disable(&ctx->panel);
	if (o82_unprepare(&ctx->panel))
		dev_warn(&dsi->dev, "Panel power-down failed during removal\n");
	mipi_dsi_detach(ctx->dsi[1]);
	mipi_dsi_detach(ctx->dsi[0]);
	drm_panel_remove(&ctx->panel);
	mipi_dsi_device_unregister(ctx->dsi[1]);
}

static void o82_shutdown(struct mipi_dsi_device *dsi)
{
	struct o82_panel *ctx = mipi_dsi_get_drvdata(dsi);

	qcom_uke_dsi_abm_register(dsi, &ctx->panel, NULL);
	if (ctx->oem_refresh_modes)
		qcom_uke_dsi_dfps_register(dsi, &ctx->panel, NULL);
	o82_begin_remove(ctx);
	drm_panel_disable(&ctx->panel);
	if (o82_unprepare(&ctx->panel))
		dev_warn(&dsi->dev, "Panel power-down failed during shutdown\n");
}

static const struct of_device_id o82_match[] = {
	{ .compatible = "xiaomi,o82-36-02-0a", .data = o82_36_02_0a_profiles },
	{ .compatible = "xiaomi,o82-42-02-0b", .data = o82_42_02_0b_profiles },
	{ }
};
MODULE_DEVICE_TABLE(of, o82_match);

static struct mipi_dsi_driver o82_driver = {
	.probe = o82_probe,
	.remove = o82_remove,
	.shutdown = o82_shutdown,
	.driver = { .name = "panel-xiaomi-o82", .of_match_table = o82_match,
		    .dev_groups = o82_groups, .suppress_bind_attrs = true },
};
/* shortcut: no live panel removal until MSM GEM/bridge teardown is safe. */
static int __init o82_init(void)
{
	return mipi_dsi_driver_register(&o82_driver);
}
module_init(o82_init);
MODULE_DESCRIPTION("Xiaomi O82 dual-DSI panel with OEM timing groups");
MODULE_LICENSE("GPL");
