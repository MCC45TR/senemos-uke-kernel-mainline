/* SPDX-License-Identifier: GPL-2.0-only */
/* Included after the private FS19xx state and guard definitions. */
#ifndef UKE_FS19XX_ENABLE_CONTROL_H
#define UKE_FS19XX_ENABLE_CONTROL_H
#include "uke-fs19xx-readback.h"

static const char * const fs19xx_enable_names[] = {
	"Unavailable", "Both disabled", "RX only", "TX only", "RX and TX enabled", "Query failed",
};
static int fs19xx_enable_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	(void)kcontrol;
	return snd_ctl_enum_info(info, 1, ARRAY_SIZE(fs19xx_enable_names), fs19xx_enable_names);
}
static int fs19xx_enable_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	uke_fs_generation generation;
	unsigned long flags;
	unsigned int enabled = 0;
	bool running;
	int ret;

	value->value.enumerated.item[0] = 0;
	/* Routine desktop enumeration must not issue remote diagnostics. */
	/* Optional mixer readback: report unavailable on ordinary enumeration. */
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!fs->admitted || fs->removing || !fs->owner || fs->data.status != UKE_FS_RUNNING)
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard);
	generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!running)
		return 0;
	/* The owner mutex pins the graph until both bounded queries finish. */
	ret = q6apm_fs19xx_read_enables(apm, &enabled);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard) && fs19xx_guard.generation == generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (running)
		value->value.enumerated.item[0] = ret || enabled > 3 ? 5 : enabled + 1;
	return 0;
}

static int fs19xx_temperature_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	info->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	info->count = kcontrol->private_value == UKE_RB_RX_PREDICTION ? 9 : 5;
	info->value.integer.min = (-2147483647L - 1);
	info->value.integer.max = 2147483647L;
	return 0;
}

static int fs19xx_temperature_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	long *values = value->value.integer.value;
	union uke_rb_temperature sample;
	const bool prediction = kcontrol->private_value == UKE_RB_RX_PREDICTION;
	uke_fs_generation generation;
	unsigned long flags;
	unsigned int i;
	bool running;
	int ret;

	/* Availability and four coil temperatures, or four ambient and predicted
	 * temperatures for the prediction control.
	 */
	memset(values, 0, (prediction ? 9 : 5) * sizeof(*values));
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!prediction)
		fs->model_match = 0;
	if (!fs->admitted || fs->removing || !fs->owner || fs->data.status != UKE_FS_RUNNING)
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard);
	generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!running)
		return 0;
	ret = prediction ? q6apm_fs19xx_read_prediction(apm, &sample.prediction) :
			  q6apm_fs19xx_read_coil(apm, &sample.coil, &fs->data);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard) && fs19xx_guard.generation == generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (ret || !running)
		return 0;
	if (!prediction) {
		fs->model_generation = generation;
		fs->model_match = sample.coil.model_match;
	}
	values[0] = 1;
	for (i = 0; i < 4; i++)
		values[1 + i] = prediction ? sample.prediction.ambient_x10[i] :
					    sample.coil.temperature_q12[i];
	if (prediction) {
		for (i = 0; i < 4; i++)
			values[5 + i] = sample.prediction.predicted_x10[i];
	}
	return 0;
}

#define UKE_FS19XX_ENABLE_CONTROL \
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "FS19xx DSP Enable State", \
	  .access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE, \
	  .info = fs19xx_enable_info, .get = fs19xx_enable_get }
#define UKE_FS19XX_PREDICTION_CONTROL \
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "FS19xx DSP Prediction x10", \
	  .access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE, \
	  .info = fs19xx_temperature_info, .get = fs19xx_temperature_get, \
	  .private_value = UKE_RB_RX_PREDICTION }
#define UKE_FS19XX_COIL_CONTROL \
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "FS19xx DSP Coil Temperature Q12", \
	  .access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE, \
	  .info = fs19xx_temperature_info, .get = fs19xx_temperature_get, \
	  .private_value = UKE_RB_RX_COIL }
static int fs19xx_bsg_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *info)
{
	(void)kcontrol;
	info->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	info->count = 7;
	info->value.integer.min = (-2147483647L - 1);
	info->value.integer.max = 2147483647L;
	return 0;
}

static int fs19xx_bsg_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct q6apm *apm = dev_get_drvdata(component->dev);
	struct q6apm_fs19xx *fs = apm->fs19xx;
	long *values = value->value.integer.value;
	struct uke_rb_bsg_info sample;
	uke_fs_generation generation;
	unsigned long flags;
	bool running;
	int ret;

	memset(values, 0, 7 * sizeof(*values));
	if (!fs || !capable_noaudit(CAP_SYS_RAWIO))
		return 0;
	guard(mutex)(&fs->lock);
	if (!fs->admitted || fs->removing || !fs->owner || fs->data.status != UKE_FS_RUNNING)
		return 0;
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard);
	generation = fs19xx_guard.generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (!running)
		return 0;

	ret = q6apm_fs19xx_read_bsg_info(apm, &sample);
	spin_lock_irqsave(&fs19xx_guard_lock, flags);
	running = uke_fs_guard_running(&fs19xx_guard) && fs19xx_guard.generation == generation;
	spin_unlock_irqrestore(&fs19xx_guard_lock, flags);
	if (ret || !running)
		return 0;

	/* Transport availability followed by the fitted monitor metadata. */
	values[0] = 1;
	values[1] = sample.voltage_mode;
	values[2] = sample.voltage_enabled;
	values[3] = sample.voltage_interval_ms;
	values[4] = sample.temperature_mode;
	values[5] = sample.temperature_enabled;
	values[6] = sample.temperature_interval_ms;
	return 0;
}

static const struct snd_kcontrol_new fs19xx_bsg_control = {
	.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
	.name = "FS19xx DSP BSG Monitor Info",
	.access = SNDRV_CTL_ELEM_ACCESS_READ | SNDRV_CTL_ELEM_ACCESS_VOLATILE,
	.info = fs19xx_bsg_info,
	.get = fs19xx_bsg_get,
};
#endif
