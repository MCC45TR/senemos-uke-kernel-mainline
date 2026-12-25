/* SPDX-License-Identifier: GPL-2.0-only */
/* Ambient white balance for the fitted Uke display. */

#include <linux/string.h>

#if IS_REACHABLE(CONFIG_IIO)
#define O82_AMBIENT_ONE 4096
#define O82_AMBIENT_DEADBAND 224
#define O82_AMBIENT_STEP 328
#define O82_AMBIENT_STALE_SECONDS 25
#define O82_BALANCE_PERCENT_MASK 127U
#define O82_BALANCE_BLUE_SHIFT 7
#define O82_BALANCE_STRENGTH_SHIFT 14
#define O82_BALANCE_AUTOMATIC BIT(21)

static bool ambient_white_balance = true;
module_param(ambient_white_balance, bool, 0444);
MODULE_PARM_DESC(ambient_white_balance, "Enable sensor-based ambient white balance on the DT-connected Uke O82 panel");
MODULE_IMPORT_NS("IIO_CONSUMER");

static DEFINE_MUTEX(o82_balance_lock);
static struct o82_panel *o82_balance_panel;
static u32 o82_balance = O82_BALANCE_AUTOMATIC | (100U << O82_BALANCE_STRENGTH_SHIFT);

static unsigned int o82_balance_percent(u32 settings, unsigned int shift)
{
	return (settings >> shift) & O82_BALANCE_PERCENT_MASK;
}

static unsigned int o82_balance_gain(u32 settings, unsigned int channel,
				     unsigned int adaptive)
{
	return min_t(unsigned int, O82_AMBIENT_ONE, adaptive +
		     DIV_ROUND_CLOSEST(o82_balance_percent(settings, channel) *
				       O82_AMBIENT_ONE, 100));
}

static bool o82_balance_adapts(u32 settings)
{
	return (settings & O82_BALANCE_AUTOMATIC) &&
	       o82_balance_percent(settings, O82_BALANCE_STRENGTH_SHIFT);
}

static int o82_balance_set(const char *value, const struct kernel_param *kp)
{
	unsigned int fields[4], i;
	char text[24], *word, *next;
	u32 settings;

	if (strscpy(text, value, sizeof(text)) < 0)
		return -EINVAL;
	next = strim(text);
	for (i = 0; i < ARRAY_SIZE(fields); i++) {
		word = strsep(&next, ",");
		if (!word || kstrtouint(word, 10, &fields[i]))
			return -EINVAL;
	}
	if (next || fields[0] > 100 || fields[1] > 100 ||
	    fields[2] > 1 || fields[3] > 100)
		return -EINVAL;
	settings = fields[0] | (fields[1] << O82_BALANCE_BLUE_SHIFT) |
		   (fields[3] << O82_BALANCE_STRENGTH_SHIFT) |
		   (fields[2] ? O82_BALANCE_AUTOMATIC : 0);

	guard(mutex)(&o82_balance_lock);
	if (settings == READ_ONCE(o82_balance))
		return 0;
	WRITE_ONCE(o82_balance, settings);
	if (o82_balance_panel)
		mod_delayed_work(system_freezable_wq,
				 &o82_balance_panel->ambient_work, 0);
	return 0;
}

static int o82_balance_get(char *buf, const struct kernel_param *kp)
{
	u32 settings = READ_ONCE(o82_balance);

	return scnprintf(buf, PAGE_SIZE, "%u,%u,%u,%u",
			 o82_balance_percent(settings, 0),
			 o82_balance_percent(settings, O82_BALANCE_BLUE_SHIFT),
			 !!(settings & O82_BALANCE_AUTOMATIC),
			 o82_balance_percent(settings, O82_BALANCE_STRENGTH_SHIFT));
}

static const struct kernel_param_ops o82_balance_ops = {
	.set = o82_balance_set,
	.get = o82_balance_get,
};
module_param_cb(white_balance, &o82_balance_ops, NULL, 0644);
MODULE_PARM_DESC(white_balance, "O82 white balance: red reduction,blue reduction,automatic (0/1),strength, as percentages");

static s32 o82_ambient_target(unsigned int sample, unsigned int reference)
{
	unsigned int high = max(sample, reference);
	unsigned int low = min(sample, reference);
	u32 distance;

	if (!low)
		return 0;
	distance = min_t(u32, O82_AMBIENT_ONE,
			 div_u64((u64)(high - low) * (2 * O82_AMBIENT_ONE), high));
	if (distance <= O82_AMBIENT_DEADBAND)
		return 0;
	distance = (distance - O82_AMBIENT_DEADBAND) * O82_AMBIENT_ONE /
		(O82_AMBIENT_ONE - O82_AMBIENT_DEADBAND);
	return sample < reference ? -(s32)distance : (s32)distance;
}

static bool o82_ambient_identity(const struct drm_property_blob *blob, unsigned int size)
{
	const struct drm_color_lut *table;
	unsigned int i;

	if (!blob)
		return true;
	if (size != 1024 || blob->length != size * sizeof(*table))
		return false;
	table = blob->data;
	for (i = 0; i < size; i++)
		if (drm_color_lut_extract(table[i].red, 10) != i ||
		    drm_color_lut_extract(table[i].green, 10) != i ||
		    drm_color_lut_extract(table[i].blue, 10) != i)
			return false;
	return true;
}

/*
 * Keep one noisy reading from jumping directly from warm to cool. This
 * limits changes to the LUT already owned by the driver. Yielding to a
 * compositor HDR or custom colour state still takes effect immediately.
 */
static s32 o82_ambient_limit_shift(s32 applied, s32 requested)
{
	if ((applied > 0 && requested < 0) || (applied < 0 && requested > 0))
		requested = 0;
	return applied + clamp_t(s32, requested - applied,
				 -O82_AMBIENT_STEP, O82_AMBIENT_STEP);
}

static int o82_ambient_commit(struct o82_panel *ctx,
			      struct drm_connector *connector,
			      unsigned int generation, u32 settings, s32 requested)
{
	struct drm_modeset_acquire_ctx locks;
	struct drm_connector_state *output;
	struct drm_crtc_state *crtc_state;
	struct drm_atomic_commit *state;
	bool foreign_color;
	unsigned int red, blue;
	u32 previous;
	s32 shift;
	int ret;

	/* With no correction to apply or restore, leave DRM state untouched. */
	if (!requested && !o82_balance_percent(settings, 0) &&
	    !o82_balance_percent(settings, O82_BALANCE_BLUE_SHIFT) &&
	    !ctx->ambient_correcting)
		return -EALREADY;

	state = drm_atomic_commit_alloc(connector->dev);
	if (!state)
		return -ENOMEM;
	drm_modeset_acquire_init(&locks, 0);

retry:
	state->acquire_ctx = &locks;
	output = drm_atomic_get_connector_state(state, connector);
	if (IS_ERR(output)) {
		ret = PTR_ERR(output);
		goto out;
	}
	if (!output->crtc || !READ_ONCE(ctx->ambient_on) ||
	    settings != READ_ONCE(o82_balance) ||
	    generation != READ_ONCE(ctx->ambient_generation)) {
		ret = -EAGAIN;
		goto out;
	}
	crtc_state = drm_atomic_get_crtc_state(state, output->crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto out;
	}
	if (!crtc_state->active || crtc_state->connector_mask != drm_connector_mask(connector)) {
		ret = -EAGAIN;
		goto out;
	}

	previous = qcom_uke_dpu_panel_balance(crtc_state, connector);
	foreign_color = output->hdr_output_metadata ||
		output->colorspace != DRM_MODE_COLORIMETRY_DEFAULT ||
		crtc_state->ctm || crtc_state->degamma_lut ||
		!o82_ambient_identity(crtc_state->gamma_lut, output->crtc->gamma_size);
	if (o82_balance_adapts(settings) && !foreign_color)
		shift = o82_ambient_limit_shift(previous ? ctx->ambient_applied : 0, requested);
	else
		shift = 0;
	red = foreign_color ? 0 :
		o82_balance_gain(settings, 0, max(shift, 0));
	blue = foreign_color ? 0 :
		o82_balance_gain(settings, O82_BALANCE_BLUE_SHIFT, max(-shift, 0));
	if (previous == (red | ((u32)blue << 16))) {
		ctx->ambient_correcting = previous != 0;
		if (!foreign_color) {
			ctx->ambient_applied = shift;
			ctx->ambient_applied_settings = settings;
		}
		ret = 0;
		goto out;
	}
	/* Always finish a return to manual gains, even for a sub-step tail. */
	if (previous && shift && settings == ctx->ambient_applied_settings &&
	    abs(shift - ctx->ambient_applied) < O82_AMBIENT_STEP) {
		ret = 0;
		goto out;
	}

	/* A passive sensor update must never restart the active panel. */
	state->allow_modeset = false;
	ret = qcom_uke_dpu_set_panel_balance(crtc_state, connector, red, blue);
	if (ret)
		goto out;
	ret = drm_atomic_commit(state);
	if ((ret == -EINVAL || ret == -ENAVAIL) &&
	    drm_atomic_crtc_needs_modeset(crtc_state))
		ret = -EAGAIN;
	if (!ret) {
		ctx->ambient_correcting = red || blue;
		ctx->ambient_applied = shift;
		ctx->ambient_applied_settings = settings;
	}
out:
	if (ret == -EDEADLK) {
		drm_atomic_commit_clear(state);
		ret = drm_modeset_backoff(&locks);
		if (!ret)
			goto retry;
	}
	drm_atomic_commit_put(state);
	drm_modeset_drop_locks(&locks);
	drm_modeset_acquire_fini(&locks);
	return ret;
}

static void o82_ambient_work(struct work_struct *work)
{
	struct o82_panel *ctx = container_of(to_delayed_work(work),
					     struct o82_panel, ambient_work);
	struct device *dev = &ctx->dsi[0]->dev;
	struct device_node *input;
	struct drm_connector *connector;
	struct iio_channel *channel;
	unsigned int generation;
	u32 settings = READ_ONCE(o82_balance);
	unsigned long delay = msecs_to_jiffies(10000);
	s32 target = 0;
	s32 shift = 0;
	int value = 0;
	int ret;

	mutex_lock(&ctx->lock);
	if (!ctx->ambient_on || ctx->removing) {
		mutex_unlock(&ctx->lock);
		return;
	}
	generation = ctx->ambient_generation;
	connector = ctx->ambient_connector;
	drm_connector_get(connector);
	mutex_unlock(&ctx->lock);

	if (!o82_balance_adapts(settings)) {
		ctx->ambient_reference = 0;
		ctx->ambient_filtered = 0;
		goto apply;
	}

	input = of_parse_phandle(dev->of_node, "xiaomi,ambient-color-input", 0);
	channel = input && of_device_is_compatible(input, "xiaomi,uke-o82-ambient-color-input") ?
		fwnode_iio_channel_get_by_name(of_fwnode_handle(input), "ambient-color") :
		ERR_PTR(-ENODEV);
	of_node_put(input);
	if (IS_ERR(channel)) {
		ret = PTR_ERR(channel);
	} else {
		ret = iio_read_channel_raw(channel, &value);
		iio_channel_release(channel);
	}
	if (generation != READ_ONCE(ctx->ambient_generation) ||
	    settings != READ_ONCE(o82_balance))
		goto next;
	if (ret >= 0 && value > 0) {
		/* Do not blend in expired samples after a long suspend or outage. */
		if (ktime_get_boottime_seconds() - ctx->ambient_last_sample >=
		    O82_AMBIENT_STALE_SECONDS)
			ctx->ambient_filtered = 0;
		if (!ctx->ambient_reference)
			ctx->ambient_reference = value;
		target = o82_ambient_target(value, ctx->ambient_reference);
		ctx->ambient_filtered += (target - ctx->ambient_filtered) * 2 / 5;
		if (abs(target) < O82_AMBIENT_STEP &&
		    abs(ctx->ambient_filtered) < O82_AMBIENT_STEP)
			ctx->ambient_filtered = 0;
		ctx->ambient_last_sample = ktime_get_boottime_seconds();
	} else if (ktime_get_boottime_seconds() - ctx->ambient_last_sample >=
		   O82_AMBIENT_STALE_SECONDS) {
		ctx->ambient_filtered = 0;
		if (ctx->ambient_correcting)
			dev_warn_ratelimited(dev, "O82 front color reading unavailable: %d\n", ret);
	}
	shift = DIV_ROUND_CLOSEST(ctx->ambient_filtered *
				  (s32)o82_balance_percent(settings, O82_BALANCE_STRENGTH_SHIFT), 100);
apply:
	ret = o82_ambient_commit(ctx, connector, generation, settings, shift);
	if (ret && ret != -EAGAIN && ret != -EALREADY)
		dev_warn_ratelimited(dev, "O82 ambient color atomic update refused: %d\n", ret);
next:
	drm_connector_put(connector);
	mutex_lock(&ctx->lock);
	if (ctx->ambient_on && !ctx->removing && generation == ctx->ambient_generation) {
		settings = READ_ONCE(o82_balance);
		if (o82_balance_adapts(settings) ||
		    (settings != ctx->ambient_applied_settings &&
		     (ctx->ambient_correcting || o82_balance_percent(settings, 0) ||
		      o82_balance_percent(settings, O82_BALANCE_BLUE_SHIFT))))
			queue_delayed_work(system_freezable_wq, &ctx->ambient_work, delay);
	}
	mutex_unlock(&ctx->lock);
}

static void o82_ambient_init(struct o82_panel *ctx)
{
	INIT_DELAYED_WORK(&ctx->ambient_work, o82_ambient_work);
}

static void o82_ambient_start(struct o82_panel *ctx)
{
	if (!ambient_white_balance || ctx->ambient_on ||
	    !ctx->connector ||
	    !of_property_present(ctx->dsi[0]->dev.of_node, "xiaomi,ambient-color-input"))
		return;
	ctx->ambient_connector = ctx->connector;
	drm_connector_get(ctx->ambient_connector);
	WRITE_ONCE(ctx->ambient_on, true);
	scoped_guard(mutex, &o82_balance_lock)
		o82_balance_panel = ctx;
	queue_delayed_work(system_freezable_wq, &ctx->ambient_work, msecs_to_jiffies(1000));
}

static void o82_ambient_stop(struct o82_panel *ctx)
{
	WRITE_ONCE(ctx->ambient_generation, ctx->ambient_generation + 1);
	WRITE_ONCE(ctx->ambient_on, false);
	scoped_guard(mutex, &o82_balance_lock) {
		if (o82_balance_panel == ctx)
			o82_balance_panel = NULL;
	}
	cancel_delayed_work(&ctx->ambient_work);
	if (ctx->ambient_connector) {
		drm_connector_put(ctx->ambient_connector);
		ctx->ambient_connector = NULL;
	}
}

static void o82_ambient_fini(struct o82_panel *ctx)
{
	cancel_delayed_work_sync(&ctx->ambient_work);
}
#else
static void o82_ambient_init(struct o82_panel *ctx) {}
static void o82_ambient_start(struct o82_panel *ctx) {}
static void o82_ambient_stop(struct o82_panel *ctx) {}
static void o82_ambient_fini(struct o82_panel *ctx) {}
#endif
