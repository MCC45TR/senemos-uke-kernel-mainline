/* SPDX-License-Identifier: GPL-2.0-only */
/* Included after the common property helpers. No raw firmware ABI is exported. */
#ifndef QCOM_BATTMGR_UKE_CONTROL_H
#define QCOM_BATTMGR_UKE_CONTROL_H

#define UKE_CHARGE_LEASE_MAX_NS (30ULL * NSEC_PER_SEC)

static bool qcom_battmgr_uke_current_live(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	return IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT) &&
		battmgr->control.current_admitted && battmgr->control.current_verified &&
		battmgr->service_up && !tx->desynced && !tx->suspended && !tx->removing &&
		ktime_get_boottime_ns() < battmgr->control.current_until_ns &&
		battmgr->control.current_generation == tx->generation &&
		battmgr->control.current_firmware == tx->firmware_generation &&
		battmgr->control.current_source == tx->source_generation;
}

static bool qcom_battmgr_uke_measurement_live(struct qcom_battmgr *battmgr)
{
	u64 now = ktime_get_boottime_ns();

	return battmgr->control.measurement_ns && now >= battmgr->control.measurement_ns &&
		now - battmgr->control.measurement_ns <= 5ULL * NSEC_PER_SEC &&
		battmgr->control.measurement_generation == battmgr->transaction.generation &&
		qcom_battmgr_uke_control_live(battmgr, false);
}

static bool qcom_battmgr_uke_readback_live(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	return battmgr->control.verified && battmgr->service_up &&
		!tx->desynced && !tx->suspended && !tx->removing &&
		ktime_get_boottime_ns() < battmgr->control.verified_until_ns &&
		battmgr->control.verified_generation == tx->generation &&
		battmgr->control.verified_firmware == tx->firmware_generation &&
		battmgr->control.verified_source == tx->source_generation;
}

static int qcom_battmgr_uke_control_check(struct qcom_battmgr *battmgr)
{
	unsigned long flags;
	bool valid;

	lockdep_assert_held(&battmgr->lock);
	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	valid = qcom_battmgr_uke_control_live(battmgr, true);
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	return valid ? 0 : -EACCES;
}

struct qcom_battmgr_uke_protection {
	u64 instance, received_ns;
	u32 generation, firmware, source, enabled, moisture;
};

/* Fixed OEM USB properties only; a reported clear state is not a wet-test result. */
static int qcom_battmgr_uke_protection_read(struct qcom_battmgr *battmgr,
					 struct qcom_battmgr_uke_protection *result)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u32 generation = qcom_battmgr_uke_generation(battmgr);
	u64 began = ktime_get_boottime_ns(), now;
	unsigned long flags;
	int ret;

	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_MOISTURE_EN, 0);
	if (!ret)
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						    USB_MOISTURE_STATUS, 0);
	spin_lock_irqsave(&tx->lock, flags);
	now = ktime_get_boottime_ns();
	if (!ret && (!battmgr->service_up || tx->desynced || tx->suspended || tx->removing ||
		     generation != tx->generation || now < began ||
		     now - began > 5ULL * NSEC_PER_SEC ||
		     battmgr->usb.moisture_enabled > 1 || battmgr->usb.moisture_status > 1))
		ret = -ESTALE;

	if (ret) {
		/* A failed refresh breaks dry continuity. Preserve all latches
		 * and ownership, but never advertise the older sample as live.
		 */
		battmgr->protection.received_ns = 0;
		battmgr->protection.dry_since_ns = 0;
		battmgr->protection.dry_last_ns = 0;
		battmgr->protection.dry_samples = 0;
	} else {
		*result = (struct qcom_battmgr_uke_protection) {
			.instance = tx->instance_ns, .received_ns = now,
			.generation = generation, .firmware = tx->firmware_generation,
			.source = tx->source_generation, .enabled = battmgr->usb.moisture_enabled,
			.moisture = battmgr->usb.moisture_status,
		};
		if (battmgr->protection.firmware != result->firmware ||
		    battmgr->protection.source != result->source) {
			battmgr->protection.inhibit_verified = false;
			battmgr->protection.inhibit_owned = false;
			battmgr->protection.dry_since_ns = 0;
			battmgr->protection.dry_samples = 0;
		}
		battmgr->protection.received_ns = result->received_ns;
		battmgr->protection.generation = result->generation;
		battmgr->protection.firmware = result->firmware;
		battmgr->protection.source = result->source;
		battmgr->protection.enabled = result->enabled;
		battmgr->protection.moisture = result->moisture;
		if (result->moisture) {
			battmgr->protection.wet_latched = true;
			battmgr->protection.dry_since_ns = 0;
			battmgr->protection.dry_samples = 0;
		}
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	return ret;
}

static int qcom_battmgr_uke_external_guard(struct qcom_battmgr *battmgr)
{
	static const char * const names[] = { "charger", "connector", "connector2" };
	struct iio_channel *channel;
	enum iio_chan_type type;
	unsigned int i;
	int temperature, ret;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		if (battmgr->control.external_min[i] >= battmgr->control.external_max[i])
			return -EACCES;
		channel = iio_channel_get(battmgr->dev->parent, names[i]);
		if (IS_ERR(channel))
			return PTR_ERR(channel);
		ret = iio_get_channel_type(channel, &type);
		if (!ret && type != IIO_TEMP)
			ret = -ENODATA;
		if (!ret)
			ret = iio_read_channel_processed(channel, &temperature);
		iio_channel_release(channel);
		if (ret)
			return ret;
		/* These processed channels are milli-Celsius, not battery deci-Celsius. */
		if (temperature < battmgr->control.external_min[i] ||
		    temperature >= battmgr->control.external_max[i])
			return -ERANGE;
	}
	return 0;
}

static int qcom_battmgr_uke_protection_guard(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_protection state;
	int ret = qcom_battmgr_uke_protection_read(battmgr, &state);

	if (ret)
		return ret;
	if (!state.enabled || state.moisture || battmgr->protection.wet_latched || battmgr->protection.faults)
		return -EACCES;
	return qcom_battmgr_uke_external_guard(battmgr);
}

static ssize_t uke_charge_protection_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_protection state;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_protection_read(battmgr, &state);
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "1 %llu %u %u %u %llu %u %u\n",
		state.instance, state.generation, state.firmware, state.source,
		state.received_ns, state.enabled, state.moisture);
}
static struct device_attribute dev_attr_uke_charge_protection =
	__ATTR(uke_charge_protection, 0400, uke_charge_protection_show, NULL);

static int qcom_battmgr_uke_moisture_enable(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_protection before, after;
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_USB_PROPERTY_SET),
		.property = cpu_to_le32(USB_MOISTURE_EN), .value = cpu_to_le32(1),
	};
	u32 generation = qcom_battmgr_uke_generation(battmgr);
	int ret = qcom_battmgr_uke_control_check(battmgr);

	if (ret)
		return ret;
	if (battmgr->control.moisture_uncertain)
		return -EUCLEAN;
	ret = qcom_battmgr_uke_external_guard(battmgr);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (ret)
		return ret;
	if (battmgr->usb.online)
		return -EBUSY;
	ret = qcom_battmgr_uke_protection_read(battmgr, &before);
	if (ret)
		return ret;
	if (before.generation != generation)
		return -ESTALE;
	if (before.enabled)
		return 0;
	battmgr->control.moisture_generation = generation;
	battmgr->control.moisture_enabling = true;
	battmgr->control.moisture_uncertain = true;
	ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	battmgr->control.moisture_enabling = false;
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_protection_read(battmgr, &after);
	if (ret)
		return ret;
	if (!after.enabled || after.generation != generation ||
	    after.instance != before.instance || after.firmware != before.firmware ||
	    after.source != before.source)
		return -EREMOTEIO;
	battmgr->control.moisture_uncertain = false;
	return 0;
}

static ssize_t uke_charge_moisture_enable_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_moisture_enable(battmgr);
	mutex_unlock(&battmgr->lock);
	return ret ? ret : (ssize_t)count;
}
static struct device_attribute dev_attr_uke_charge_moisture_enable =
	__ATTR(uke_charge_moisture_enable, 0200, NULL, uke_charge_moisture_enable_store);

static int qcom_battmgr_uke_input_suspend(struct qcom_battmgr *battmgr, bool write, bool suspend)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(write ? UKE_INPUT_SUSPEND_SET : UKE_INPUT_SUSPEND_GET),
		.property = cpu_to_le32(UKE_INPUT_SUSPEND_PROPERTY),
		.value = cpu_to_le32(write && suspend),
	};
	int ret = qcom_battmgr_uke_control_check(battmgr);

	if (ret)
		return ret;
	battmgr->protection.inhibit_verified = false;
	if (write) {
		battmgr->protection.inhibit_uncertain = true;
		battmgr->protection.inhibit_verified = false;
	}
	battmgr->control.safety_request = true;
	ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	battmgr->control.safety_request = false;
	if (!ret && !write) {
		battmgr->protection.inhibit_readback_ns = ktime_get_boottime_ns();
		battmgr->protection.inhibit_verified = battmgr->control.input_suspended &&
			(battmgr->protection.wet_latched || battmgr->protection.faults);
	}
	return ret;
}

/* Bit 0: board thermal, bit 1: battery health/thermal, bit 2: voltage/current,
 * bit 3: failed/missing/old measurements. Limits require periodic-guard evidence.
 */
static u32 qcom_battmgr_uke_charge_faults(struct qcom_battmgr *battmgr)
{
	const unsigned int properties[] = { BATT_HEALTH, BATT_PRESENT, BATT_TEMP, BATT_VOLT_NOW, BATT_CURR_NOW };
	u64 began = ktime_get_boottime_ns();
	s64 absolute_current;
	u32 faults = 0;
	unsigned int i;
	int ret = qcom_battmgr_uke_external_guard(battmgr);

	if (ret)
		faults |= ret == -ERANGE ? 1 : 8;
	for (i = 0; i < ARRAY_SIZE(properties); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, properties[i], 0);
		if (ret)
			return faults | 8;
	}
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD ||
	    (s32)battmgr->status.temperature < battmgr->control.temperature_min ||
	    (s32)battmgr->status.temperature >= battmgr->control.temperature_max)
		faults |= 2;
	absolute_current = battmgr->status.current_now;
	if (absolute_current < 0)
		absolute_current = -absolute_current;
	if (battmgr->status.voltage_now < battmgr->control.voltage_min_uv ||
	    battmgr->status.voltage_now > battmgr->control.voltage_max_uv ||
	    absolute_current > battmgr->control.current_abs_max_ua)
		faults |= 4;
	if (ktime_get_boottime_ns() < began || ktime_get_boottime_ns() - began > 5ULL * NSEC_PER_SEC)
		faults |= 8;
	return faults;
}

/* The two dry observations and final readback must cover the same session. */
static bool qcom_battmgr_uke_dry_live(struct qcom_battmgr *battmgr,
				      const struct qcom_battmgr_uke_protection *first, u64 began)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u64 now = ktime_get_boottime_ns();

	lockdep_assert_held(&tx->lock);
	return qcom_battmgr_uke_control_live(battmgr, true) &&
	       first->instance == tx->instance_ns && first->generation == tx->generation &&
	       first->firmware == tx->firmware_generation &&
	       first->source == tx->source_generation &&
	       now >= began && now - began <= 5ULL * NSEC_PER_SEC;
}

/* Never release another controller's inhibit or restore after an uncertain SET. */
static int qcom_battmgr_uke_wet_guard_step(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_protection state, last;
	unsigned long flags;
	u64 now = ktime_get_boottime_ns();
	u32 faults;
	int ret = qcom_battmgr_uke_control_check(battmgr);

	if (ret)
		return ret;
	if (battmgr->protection.inhibit_uncertain)
		return -EUCLEAN;
	ret = qcom_battmgr_uke_protection_read(battmgr, &state);
	if (ret)
		return ret;
	faults = qcom_battmgr_uke_charge_faults(battmgr);
	if (!state.enabled)
		faults |= 8;
	battmgr->protection.faults |= faults;
	if (!state.moisture && !battmgr->protection.wet_latched && !battmgr->protection.faults)
		return 0;
	ret = qcom_battmgr_uke_input_suspend(battmgr, false, false);
	if (ret)
		return ret;
	if (state.moisture || faults) {
		battmgr->protection.dry_since_ns = 0;
		battmgr->protection.dry_samples = 0;
		battmgr->protection.inhibit_verified = false;
		if (!battmgr->control.input_suspended) {
			ret = qcom_battmgr_uke_input_suspend(battmgr, true, true);
			if (ret)
				return ret;
			ret = qcom_battmgr_uke_input_suspend(battmgr, false, false);
			if (ret)
				return ret;
			if (!battmgr->control.input_suspended)
				return -EREMOTEIO;
			battmgr->protection.inhibit_owned = true;
		}
		battmgr->protection.inhibit_verified = true;
		battmgr->protection.inhibit_uncertain = false;
		return 0;
	}
	/* Repeated clear reports are required; this delay is not a drying guarantee. */
	if (!battmgr->protection.dry_since_ns || now < battmgr->protection.dry_last_ns ||
	    now - battmgr->protection.dry_last_ns > 5ULL * NSEC_PER_SEC) {
		battmgr->protection.dry_since_ns = now;
		battmgr->protection.dry_samples = 0;
	}
	battmgr->protection.dry_last_ns = now;
	if (battmgr->protection.dry_samples < 3)
		battmgr->protection.dry_samples++;
	if (now < battmgr->protection.dry_since_ns ||
	    now - battmgr->protection.dry_since_ns < 30ULL * NSEC_PER_SEC ||
	    battmgr->protection.dry_samples < 3)
		return 0;
	ret = qcom_battmgr_uke_external_guard(battmgr);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_HEALTH, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_PRESENT, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_TEMP, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_VOLT_NOW, 0);
	if (ret)
		return ret;
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD ||
	    (s32)battmgr->status.temperature < battmgr->control.temperature_min ||
	    (s32)battmgr->status.temperature >= battmgr->control.temperature_max ||
	    battmgr->status.voltage_now < battmgr->control.voltage_min_uv ||
	    battmgr->status.voltage_now > battmgr->control.voltage_max_uv)
		return -ERANGE;
	ret = qcom_battmgr_uke_protection_read(battmgr, &last);
	if (ret)
		return ret;
	if (!last.enabled || last.moisture)
		return -EACCES;
	spin_lock_irqsave(&tx->lock, flags);
	if (!qcom_battmgr_uke_dry_live(battmgr, &state, now))
		ret = -ESTALE;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	if (battmgr->protection.inhibit_owned) {
		if (!battmgr->control.input_suspended)
			return -EUCLEAN;
		ret = qcom_battmgr_uke_input_suspend(battmgr, true, false);
		if (ret)
			return ret;
		ret = qcom_battmgr_uke_input_suspend(battmgr, false, false);
		if (ret)
			return ret;
		if (battmgr->control.input_suspended)
			return -EREMOTEIO;
	}
	spin_lock_irqsave(&tx->lock, flags);
	if (!qcom_battmgr_uke_dry_live(battmgr, &state, now)) {
		spin_unlock_irqrestore(&tx->lock, flags);
		return -ESTALE;
	}
	battmgr->protection.inhibit_owned = false;
	battmgr->protection.inhibit_uncertain = false;
	battmgr->protection.wet_latched = false;
	battmgr->protection.faults = 0;
	battmgr->protection.inhibit_verified = false;
	battmgr->protection.dry_since_ns = 0;
	battmgr->protection.dry_samples = 0;
	spin_unlock_irqrestore(&tx->lock, flags);
	return 0;
}

static int qcom_battmgr_uke_wet_guard(struct qcom_battmgr *battmgr)
{
	int ret = qcom_battmgr_uke_wet_guard_step(battmgr);

	if (ret) {
		battmgr->protection.dry_since_ns = 0;
		battmgr->protection.dry_samples = 0;
	}
	return ret;
}

static ssize_t uke_charge_wet_guard_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_wet_guard(battmgr);
	mutex_unlock(&battmgr->lock);
	return ret ? ret : (ssize_t)count;
}
static struct device_attribute dev_attr_uke_charge_wet_guard =
	__ATTR(uke_charge_wet_guard, 0200, NULL, uke_charge_wet_guard_store);

/* Caller holds the transaction lock; cache validity never grants control. */
static bool qcom_battmgr_uke_protection_cache_live(struct qcom_battmgr *battmgr, u64 now)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	return battmgr->protection.received_ns && now >= battmgr->protection.received_ns &&
		now - battmgr->protection.received_ns <= 5ULL * NSEC_PER_SEC &&
		battmgr->protection.generation == tx->generation &&
		battmgr->protection.firmware == tx->firmware_generation &&
		battmgr->protection.source == tx->source_generation && battmgr->service_up &&
		!tx->desynced && !tx->suspended && !tx->removing;
}

static ssize_t uke_charge_protection_state_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u64 now;
	bool valid;
	unsigned long flags;
	ssize_t len;

	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	now = ktime_get_boottime_ns();
	valid = qcom_battmgr_uke_protection_cache_live(battmgr, now);
	len = sysfs_emit(buf, "1 %llu %u %u %u %llu %u %u %u %u %u %llu %u\n",
		tx->instance_ns, tx->generation, tx->firmware_generation, tx->source_generation,
		battmgr->protection.received_ns, battmgr->protection.enabled,
		battmgr->protection.moisture, valid, battmgr->protection.wet_latched,
		battmgr->protection.inhibit_verified && valid &&
		battmgr->protection.inhibit_readback_ns && now >= battmgr->protection.inhibit_readback_ns &&
		now - battmgr->protection.inhibit_readback_ns <= 5ULL * NSEC_PER_SEC,
		battmgr->protection.dry_since_ns, battmgr->protection.faults);
	spin_unlock_irqrestore(&tx->lock, flags);
	mutex_unlock(&battmgr->lock);
	return len;
}
static DEVICE_ATTR_RO(uke_charge_protection_state);

/* Explicit versioned observation; the legacy state remains passive. */
static ssize_t uke_charge_protection_observe_v2_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_protection observation;
	u64 now;
	int ret;
	bool valid, refreshed = false;
	unsigned long flags;
	ssize_t len;

	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	now = ktime_get_boottime_ns();
	valid = qcom_battmgr_uke_protection_cache_live(battmgr, now);
	spin_unlock_irqrestore(&tx->lock, flags);
	/* Stale reads perform fixed GETs only; no timer, lease, SET or replay. */
	if (!valid) {
		ret = qcom_battmgr_uke_protection_read(battmgr, &observation);
		if (ret) {
			mutex_unlock(&battmgr->lock);
			return ret;
		}
		refreshed = true;
	}
	spin_lock_irqsave(&tx->lock, flags);
	now = ktime_get_boottime_ns();
	valid = qcom_battmgr_uke_protection_cache_live(battmgr, now);
	len = sysfs_emit(buf, "2 %llu %u %u %u %llu %u %u %u %u %u %llu %u %u\n",
		tx->instance_ns, tx->generation, tx->firmware_generation, tx->source_generation,
		battmgr->protection.received_ns, battmgr->protection.enabled,
		battmgr->protection.moisture, valid, battmgr->protection.wet_latched,
		battmgr->protection.inhibit_verified && valid &&
		battmgr->protection.inhibit_readback_ns && now >= battmgr->protection.inhibit_readback_ns &&
		now - battmgr->protection.inhibit_readback_ns <= 5ULL * NSEC_PER_SEC,
		battmgr->protection.dry_since_ns, battmgr->protection.faults, refreshed);
	spin_unlock_irqrestore(&tx->lock, flags);
	mutex_unlock(&battmgr->lock);
	return len;
}
static struct device_attribute dev_attr_uke_charge_protection_observe_v2 =
	__ATTR(uke_charge_protection_observe_v2, 0400,
	       uke_charge_protection_observe_v2_show, NULL);

static int qcom_battmgr_uke_control_guard(struct qcom_battmgr *battmgr)
{
	const unsigned int props[] = {
		BATT_HEALTH, BATT_PRESENT, BATT_TEMP, BATT_VOLT_NOW, BATT_CURR_NOW,
	};
	s64 absolute_battery_current;
	u64 began = ktime_get_boottime_ns();
	u32 generation = qcom_battmgr_uke_generation(battmgr);
	unsigned long flags;
	unsigned int i;
	int ret;

	battmgr->control.measurement_ns = 0;
	ret = qcom_battmgr_uke_control_check(battmgr);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  props[i], 0);
		if (ret)
			return ret;
	}
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_TYPE, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_protection_guard(battmgr);
	if (ret)
		return ret;
	absolute_battery_current = battmgr->status.current_now;
	if (absolute_battery_current < 0)
		absolute_battery_current = -absolute_battery_current;
	if (generation != qcom_battmgr_uke_generation(battmgr))
		return -ESTALE;
	if (battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD || !battmgr->info.present ||
	    !battmgr->usb.online || battmgr->usb.usb_type != battmgr->control.usb_type ||
	    (s32)battmgr->status.temperature < battmgr->control.temperature_min ||
	    (s32)battmgr->status.temperature >= battmgr->control.temperature_max ||
	    battmgr->status.voltage_now < battmgr->control.voltage_min_uv ||
	    battmgr->status.voltage_now > battmgr->control.voltage_max_uv ||
	    absolute_battery_current > battmgr->control.current_abs_max_ua)
		return -ERANGE;
	ret = qcom_battmgr_uke_control_check(battmgr);
	if (ret)
		return ret;
	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	if (generation != battmgr->transaction.generation ||
	    ktime_get_boottime_ns() - began > 5ULL * NSEC_PER_SEC) {
		ret = -ESTALE;
	} else {
		battmgr->control.measured_temperature = (s32)battmgr->status.temperature;
		battmgr->control.measured_voltage = battmgr->status.voltage_now;
		battmgr->control.measured_current = battmgr->status.current_now;
		battmgr->control.measurement_generation = generation;
		battmgr->control.measurement_ns = began;
	}
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	return ret;
}

static int qcom_battmgr_uke_current_read(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_PROPERTY_GET),
		.property = cpu_to_le32(12),
	};
	u32 generation = qcom_battmgr_uke_generation(battmgr);
	int ret = qcom_battmgr_uke_control_check(battmgr);

	if (ret)
		return ret;
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT) || !battmgr->control.current_admitted)
		return -EOPNOTSUPP;
	ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	if (ret)
		return ret;
	if (generation != qcom_battmgr_uke_generation(battmgr))
		return -ESTALE;
	battmgr->control.current_read_generation = generation;
	return qcom_battmgr_uke_control_check(battmgr);
}

static void qcom_battmgr_uke_current_record(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	spin_lock_irqsave(&tx->lock, flags);
	battmgr->control.current_generation = tx->generation;
	battmgr->control.current_firmware = tx->firmware_generation;
	battmgr->control.current_source = tx->source_generation;
	battmgr->control.current_verified_ns = ktime_get_boottime_ns();
	battmgr->control.current_until_ns = battmgr->control.expires_ns;
	battmgr->control.current_verified = qcom_battmgr_uke_control_live(battmgr, true) &&
		battmgr->control.current_admitted && tx->generation == battmgr->control.current_read_generation;
	spin_unlock_irqrestore(&tx->lock, flags);
}

static int qcom_battmgr_uke_current_apply(struct qcom_battmgr *battmgr, u32 value)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_PROPERTY_SET),
		.property = cpu_to_le32(12),
		.value = cpu_to_le32(value),
	};
	u32 ceiling = 0;
	unsigned int i;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	battmgr->control.current_verified = false;
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT) || !battmgr->control.current_admitted)
		return -EOPNOTSUPP;
	ret = qcom_battmgr_uke_control_guard(battmgr);
	if (ret)
		return ret;
	for (i = 0; i < battmgr->control.band_count; i++) {
		const struct qcom_battmgr_uke_current_band *b = &battmgr->control.bands[i];

		if (battmgr->control.measured_temperature >= b->min_temperature &&
		    battmgr->control.measured_temperature < b->max_temperature) {
			if (battmgr->control.measured_voltage > b->voltage_max_uv)
				return -ERANGE;
			ceiling = min3(b->current_max_ua, battmgr->control.current_max_ua,
				       battmgr->control.source_budget_ua);
			break;
		}
	}
	if (!ceiling || value < battmgr->control.current_min_ua || value > ceiling)
		return -ERANGE;
	ret = qcom_battmgr_uke_current_read(battmgr);
	if (ret)
		return ret;
	if (battmgr->control.current_ua != value) {
		/* An increase is forbidden while the measured battery is discharging. */
		if (value > battmgr->control.current_ua && battmgr->control.measured_current < 0)
			return -EAGAIN;
		ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
		if (ret)
			return ret;
		ret = qcom_battmgr_uke_current_read(battmgr);
		if (ret)
			return ret;
		if (battmgr->control.current_ua != value)
			return -EREMOTEIO;
	}
	qcom_battmgr_uke_current_record(battmgr);
	return battmgr->control.current_verified ? 0 : -ESTALE;
}

static int qcom_battmgr_uke_threshold_read(struct qcom_battmgr *battmgr)
{
	const unsigned int props[] = {
		BATT_CHG_CTRL_EN, BATT_CHG_CTRL_START_THR, BATT_CHG_CTRL_END_THR,
	};
	u32 generation = qcom_battmgr_uke_generation(battmgr);
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  props[i], 0);
		if (ret)
			return ret;
	}
	if (generation != qcom_battmgr_uke_generation(battmgr))
		return -ESTALE;
	if (battmgr->info.charge_ctrl_start > battmgr->info.charge_ctrl_end ||
	    battmgr->info.charge_ctrl_end > 100)
		return -ENODATA;
	battmgr->control.readback_generation = generation;
	return qcom_battmgr_uke_control_check(battmgr);
}

static void qcom_battmgr_uke_threshold_record(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	spin_lock_irqsave(&tx->lock, flags);
	battmgr->control.verified_generation = tx->generation;
	battmgr->control.verified_firmware = tx->firmware_generation;
	battmgr->control.verified_source = tx->source_generation;
	battmgr->control.verified_ns = ktime_get_boottime_ns();
	battmgr->control.verified_until_ns = battmgr->control.expires_ns;
	battmgr->control.verified = qcom_battmgr_uke_control_live(battmgr, true) &&
		tx->generation == battmgr->control.readback_generation;
	spin_unlock_irqrestore(&tx->lock, flags);
}

static int qcom_battmgr_uke_threshold_pair(struct qcom_battmgr *battmgr,
					 unsigned int start, unsigned int end,
					 bool explicit_pair)
{
	struct qcom_battmgr_property_request enable = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_PROPERTY_SET),
		.property = cpu_to_le32(BATT_CHG_CTRL_EN + 1),
		.value = cpu_to_le32(1),
	};
	int ret;

	lockdep_assert_held(&battmgr->lock);
	battmgr->control.verified = false;
	if (start >= end || end > CHARGE_CTRL_END_THR_MAX ||
	    ((start || end != 100) &&
	     (start < CHARGE_CTRL_START_THR_MIN || start > CHARGE_CTRL_START_THR_MAX ||
	      end < CHARGE_CTRL_END_THR_MIN)))
		return -EINVAL;
	ret = qcom_battmgr_uke_control_guard(battmgr);
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_threshold_read(battmgr);
	if (ret)
		return ret;
	/* The standard 0/100 pair disables the reviewed threshold feature.
	 * Do not emulate unlimited charging with an enabled zero-start hysteresis.
	 */
	if (!start && end == 100) {
		if (battmgr->control.enabled) {
			if (!battmgr->control.may_enable)
				return -EOPNOTSUPP;
			enable.value = cpu_to_le32(0);
			ret = qcom_battmgr_request(battmgr, &enable, sizeof(enable));
			if (ret)
				return ret;
			ret = qcom_battmgr_uke_threshold_read(battmgr);
			if (ret)
				return ret;
			if (battmgr->control.enabled)
				return -EREMOTEIO;
		}
		qcom_battmgr_uke_threshold_record(battmgr);
		return battmgr->control.verified ? 0 : -ESTALE;
	}
	/* Repeated standard property writes can reuse fresh settings. An
	 * explicit pair request must reach the firmware even when they match.
	 */
	if (!explicit_pair && battmgr->control.enabled && battmgr->info.charge_ctrl_start == start &&
	    battmgr->info.charge_ctrl_end == end) {
		qcom_battmgr_uke_threshold_record(battmgr);
		return battmgr->control.verified ? 0 : -ESTALE;
	}
	if (!battmgr->control.enabled && !battmgr->control.may_enable)
		return -EOPNOTSUPP;
	/* An explicit pair carries the enable bit with the new thresholds. */
	if (!explicit_pair && !battmgr->control.enabled) {
		ret = qcom_battmgr_request(battmgr, &enable, sizeof(enable));
		if (ret)
			return ret;
		ret = qcom_battmgr_uke_threshold_read(battmgr);
		if (ret)
			return ret;
		if (!battmgr->control.enabled)
			return -EREMOTEIO;
	}
	ret = qcom_battmgr_uke_control_guard(battmgr);
	if (ret)
		return ret;
	ret = qcom_battmgr_set_charge_control(battmgr, end, end - start);
	if (ret)
		return ret;
	/* An opaque 0x48 ACK is not success: all three settings must read back. */
	ret = qcom_battmgr_uke_threshold_read(battmgr);
	if (ret)
		return ret;
	if (!battmgr->control.enabled || battmgr->info.charge_ctrl_start != start ||
	    battmgr->info.charge_ctrl_end != end)
		return -EREMOTEIO;
	qcom_battmgr_uke_threshold_record(battmgr);
	return battmgr->control.verified ? 0 : -ESTALE;
}

static int qcom_battmgr_uke_standard_threshold(struct qcom_battmgr *battmgr,
					      int value, bool start)
{
	unsigned int first, last;
	int ret;

	if (value < 0 || value > 100)
		return -EINVAL;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_control_check(battmgr);
	if (!ret)
		ret = qcom_battmgr_uke_threshold_read(battmgr);
	if (!ret) {
		first = start ? value : battmgr->control.enabled ?
			battmgr->info.charge_ctrl_start : battmgr->control.fallback_start;
		last = start ? (battmgr->control.enabled ? battmgr->info.charge_ctrl_end : 100) : value;
		if (!start && value == 100 && !battmgr->control.enabled)
			first = 0;
		ret = qcom_battmgr_uke_threshold_pair(battmgr, first, last, false);
	}
	battmgr->control.last_error = ret;
	if (ret)
		battmgr->control.verified = false;
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret;
}

static int qcom_battmgr_uke_observed_threshold(struct qcom_battmgr *battmgr,
					    enum power_supply_property prop,
					    union power_supply_propval *value);

static int qcom_battmgr_uke_control_get_property(struct power_supply *psy,
					       enum power_supply_property prop,
					       union power_supply_propval *value)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	unsigned long flags;
	int ret = 0;

	if (prop == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT) {
		mutex_lock(&battmgr->lock);
		spin_lock_irqsave(&battmgr->transaction.lock, flags);
		if (!battmgr->control.standard_clients || !qcom_battmgr_uke_current_live(battmgr) ||
		    !qcom_battmgr_uke_control_live(battmgr, false))
			ret = -ENODATA;
		else
			value->intval = battmgr->control.current_ua;
		spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
		mutex_unlock(&battmgr->lock);
		return ret;
	}
	if (prop != POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD &&
	    prop != POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD)
		return qcom_battmgr_bat_get_property(psy, prop, value);
	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	if (!qcom_battmgr_uke_readback_live(battmgr) || !battmgr->control.standard_clients ||
	    !qcom_battmgr_uke_control_live(battmgr, false))
		ret = -ENODATA;
	else
		value->intval = prop == POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD ?
			(battmgr->control.enabled ? battmgr->info.charge_ctrl_start : 0) :
			(battmgr->control.enabled ? battmgr->info.charge_ctrl_end : 100);
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	if (ret == -ENODATA)
		ret = qcom_battmgr_uke_observed_threshold(battmgr, prop, value);
	mutex_unlock(&battmgr->lock);
	return ret;
}

static int qcom_battmgr_uke_control_set_property(struct power_supply *psy,
					       enum power_supply_property prop,
					       const union power_supply_propval *value)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (prop != POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT)
		return qcom_battmgr_bat_set_property(psy, prop, value);
	if (value->intval <= 0)
		return -EINVAL;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_current_apply(battmgr, value->intval);
	battmgr->control.last_error = ret;
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret;
}

static int qcom_battmgr_uke_control_is_writeable(struct power_supply *psy,
					       enum power_supply_property prop)
{
	if (prop == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT)
		return IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT);
	return qcom_battmgr_bat_is_writeable(psy, prop);
}

static ssize_t uke_charge_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	ssize_t len;

	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	len = sysfs_emit(buf, "2 %u %u %u %u %u %llu %llu %u %u %u %u %llu %d %u %s "
		"%u %u %u %u %llu %d %u %d %llu %u %llu\n",
		IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS),
		qcom_battmgr_uke_control_live(battmgr, false), tx->generation,
		tx->firmware_generation, tx->source_generation, tx->instance_ns,
		battmgr->control.expires_ns, battmgr->control.enabled,
		battmgr->info.charge_ctrl_start, battmgr->info.charge_ctrl_end,
		qcom_battmgr_uke_readback_live(battmgr), battmgr->control.verified_ns,
		battmgr->control.last_error, battmgr->control.standard_clients,
		battmgr->control.evidence[0] ? battmgr->control.evidence : "none",
		IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT), battmgr->control.current_admitted,
		battmgr->control.current_ua, qcom_battmgr_uke_current_live(battmgr),
		battmgr->control.current_verified_ns, battmgr->control.measured_temperature,
		battmgr->control.measured_voltage, battmgr->control.measured_current,
		battmgr->control.measurement_ns, qcom_battmgr_uke_measurement_live(battmgr),
		battmgr->control.invalidation_ns);
	spin_unlock_irqrestore(&tx->lock, flags);
	mutex_unlock(&battmgr->lock);
	return len;
}
static DEVICE_ATTR_RO(uke_charge_state);

static bool qcom_battmgr_uke_settings_observation_fresh(
	const struct qcom_battmgr_uke_transaction *tx,
	const struct qcom_battmgr_uke_settings *sample, u64 now)
{
	/* Bound reuse to the burst of reads for the two standard properties. */
	return sample->received_ns && now >= sample->received_ns &&
	       now - sample->received_ns < 8ULL * NSEC_PER_MSEC &&
	       sample->instance == tx->instance_ns &&
	       sample->generation == tx->generation &&
	       sample->firmware == tx->firmware_generation &&
	       sample->source == tx->source_generation &&
	       sample->settings_generation == tx->settings_generation;
}

/* Fixed observational GETs; no admission, setters or verified-cache renewal. */
static int qcom_battmgr_uke_settings_read_mode(struct qcom_battmgr *battmgr,
				struct qcom_battmgr_uke_settings *result,
				u64 *probe_ns, bool reuse_observation)
{
	const unsigned int props[] = {
		BATT_CHG_CTRL_EN, BATT_CHG_CTRL_START_THR, BATT_CHG_CTRL_END_THR,
	};
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_settings next = { };
	u64 began = ktime_get_boottime_ns();
	unsigned long flags;
	unsigned int i;
	bool reused = false;
	int ret = 0;

	lockdep_assert_held(&battmgr->lock);
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) ||
	    battmgr->variant != QCOM_BATTMGR_UKE)
		return -EOPNOTSUPP;
	spin_lock_irqsave(&tx->lock, flags);
	if (!battmgr->service_up || !tx->instance_ns ||
	    tx->desynced || tx->suspended || tx->removing)
		ret = -EHOSTDOWN;
	else if (battmgr->control.expires_ns > began ||
		 (battmgr->control.verified && battmgr->control.verified_until_ns > began) ||
		 (battmgr->control.current_verified && battmgr->control.current_until_ns > began))
		ret = -EBUSY;
	else if (probe_ns && *probe_ns &&
		 (began < *probe_ns || began - *probe_ns < NSEC_PER_SEC))
		ret = -EAGAIN;
	else if (reuse_observation && qcom_battmgr_uke_settings_observation_fresh(
				tx, &battmgr->settings_observation, began)) {
		*result = battmgr->settings_observation;
		reused = true;
	} else {
		next.instance = tx->instance_ns;
		next.generation = tx->generation;
		next.firmware = tx->firmware_generation;
		next.source = tx->source_generation;
		next.settings_generation = tx->settings_generation;
		if (reuse_observation)
			battmgr->settings_observation.received_ns = 0;
		if (probe_ns)
			*probe_ns = began;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret || reused)
		return ret;
	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  props[i], 0);
		if (ret)
			return ret;
		if (next.generation != qcom_battmgr_uke_generation(battmgr))
			return -ESTALE;
	}
	next.received_ns = ktime_get_boottime_ns();
	spin_lock_irqsave(&tx->lock, flags);
	if (!battmgr->service_up || tx->desynced || tx->suspended || tx->removing ||
	    next.instance != tx->instance_ns || next.generation != tx->generation ||
	    next.firmware != tx->firmware_generation || next.source != tx->source_generation ||
	    next.settings_generation != tx->settings_generation ||
	    next.received_ns < began || next.received_ns - began > 3ULL * NSEC_PER_SEC)
		ret = -ESTALE;
	else {
		next.enabled = battmgr->control.enabled;
		next.start = battmgr->info.charge_ctrl_start;
		next.end = battmgr->info.charge_ctrl_end;
		if (!next.instance || next.start > next.end || next.end > 100)
			ret = -ENODATA;
		else if (reuse_observation)
			battmgr->settings_observation = next;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (!ret)
		*result = next;
	return ret;
}

static int qcom_battmgr_uke_settings_read(struct qcom_battmgr *battmgr,
				struct qcom_battmgr_uke_settings *result, bool rate_limit)
{
	return qcom_battmgr_uke_settings_read_mode(battmgr, result,
			rate_limit ? &battmgr->control.settings_probe_ns : NULL, false);
}

/* An observational read must not use the write admission's read interval. */
static int qcom_battmgr_uke_settings_change_read(struct qcom_battmgr *battmgr,
				struct qcom_battmgr_uke_settings *result)
{
	return qcom_battmgr_uke_settings_read_mode(battmgr, result,
			&battmgr->control.settings_change_probe_ns, false);
}

static int qcom_battmgr_uke_observed_threshold(struct qcom_battmgr *battmgr,
					    enum power_supply_property prop,
					    union power_supply_propval *value)
{
	struct qcom_battmgr_uke_settings result;
	int ret;

	ret = qcom_battmgr_uke_settings_read_mode(battmgr, &result, NULL, true);
	/* A changed settings epoch leaves this optional property without a value. */
	if (ret == -ESTALE)
		return -ENODATA;
	if (!ret)
		value->intval = prop == POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD ?
			(result.enabled ? result.start : 0) : (result.enabled ? result.end : 100);
	return ret;
}

static ssize_t uke_charge_settings_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_settings result;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_settings_read(battmgr, &result, true);
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "1 %llu %u %u %u %llu %u %u %u\n",
		result.instance, result.generation, result.firmware, result.source,
		result.received_ns, result.enabled, result.start, result.end);
}
static struct device_attribute dev_attr_uke_charge_settings =
	__ATTR(uke_charge_settings, 0400, uke_charge_settings_show, NULL);

/* Do not start another one-shot settings change after an ambiguous reply. */
static bool qcom_battmgr_uke_settings_uncertain(struct qcom_battmgr *battmgr)
{
	lockdep_assert_held(&battmgr->lock);
	return battmgr->night_charging.uncertain || battmgr->manual_pair.uncertain ||
	       battmgr->control.preconfigured_uncertain || battmgr->protection.inhibit_uncertain;
}

/* Enable only the firmware's existing 70/80 band with external input absent.
 * This permission cannot set a target, disable the cap, or admit another writer.
 * Firmware retains CV, FCC, JEITA and autonomous protection ownership.
 */
static int qcom_battmgr_uke_enable_existing_cap(struct qcom_battmgr *battmgr)
{
	const unsigned int props[] = { BATT_PRESENT, BATT_HEALTH };
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_settings before, after;
	struct qcom_battmgr_property_request enable = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_PROPERTY_SET),
		.property = cpu_to_le32(BATT_CHG_CTRL_EN + 1),
		.value = cpu_to_le32(1),
	};
	u64 began = ktime_get_boottime_ns();
	unsigned long flags;
	unsigned int i;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (qcom_battmgr_uke_settings_uncertain(battmgr))
		return -EUCLEAN;
	ret = qcom_battmgr_uke_settings_read(battmgr, &before, true);
	if (ret)
		return ret;
	if (before.start != 70 || before.end != 80)
		return -EOPNOTSUPP;
	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  props[i], 0);
		if (ret)
			return ret;
	}
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (ret)
		return ret;
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD ||
	    battmgr->usb.online)
		return -ERANGE;
	spin_lock_irqsave(&tx->lock, flags);
	if (!battmgr->service_up || tx->desynced || tx->suspended || tx->removing ||
	    before.instance != tx->instance_ns || before.generation != tx->generation ||
	    before.firmware != tx->firmware_generation || before.source != tx->source_generation ||
	    before.settings_generation != tx->settings_generation ||
	    ktime_get_boottime_ns() < began ||
	    ktime_get_boottime_ns() - began > 5ULL * NSEC_PER_SEC) {
		ret = -ESTALE;
	} else {
		battmgr->control.preconfigured_generation = before.generation;
		battmgr->control.preconfigured_settings_generation = before.settings_generation;
		battmgr->control.preconfigured_enable = true;
		ret = 0;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	/* No replay or rollback, including an ambiguous delivery or readback. */
	if (!before.enabled) {
		battmgr->control.preconfigured_uncertain = true;
		ret = qcom_battmgr_request(battmgr, &enable, sizeof(enable));
	}
	spin_lock_irqsave(&tx->lock, flags);
	battmgr->control.preconfigured_enable = false;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	/* Mandatory readback belongs to this one operation, not another probe. */
	ret = qcom_battmgr_uke_settings_read(battmgr, &after, false);
	if (ret)
		return ret;
	if (!after.enabled || after.start != 70 || after.end != 80 ||
	    after.instance != before.instance || after.generation != before.generation ||
	    after.firmware != before.firmware || after.source != before.source ||
	    after.received_ns < began || after.received_ns - began > 5ULL * NSEC_PER_SEC)
		return -EREMOTEIO;
	battmgr->control.preconfigured_uncertain = false;
	return 0;
}

static ssize_t uke_charge_enable_existing_cap_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_enable_existing_cap(battmgr);
	mutex_unlock(&battmgr->lock);
	return ret ? ret : (ssize_t)count;
}
static struct device_attribute dev_attr_uke_charge_enable_existing_cap =
	__ATTR(uke_charge_enable_existing_cap, 0200, NULL, uke_charge_enable_existing_cap_store);

/* Feature permission and target application are separate OEM operations.
 * Send the existing 70/80 band once, offline. No configurable target or lease.
 * Even a successful ACK/readback is not physical charge-stop or bypass proof.
 */
static int qcom_battmgr_uke_apply_existing_cap_scope(struct qcom_battmgr *battmgr,
						 bool online_reduction)
{
	const unsigned int props[] = { BATT_PRESENT, BATT_HEALTH };
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_settings before, after;
	struct qcom_battmgr_charge_ctrl_request limit = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_CHG_CTRL_LIMIT_EN),
		.enable = cpu_to_le32(1),
		.target_soc = cpu_to_le32(80),
		.delta_soc = cpu_to_le32(10),
	};
	u64 began = ktime_get_boottime_ns();
	unsigned long flags;
	unsigned int i;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (qcom_battmgr_uke_settings_uncertain(battmgr))
		return -EUCLEAN;
	if (battmgr->control.preconfigured_limit_attempted)
		return -EALREADY;
	if (online_reduction && (battmgr->protection.wet_latched || battmgr->protection.faults))
		return -EACCES;
	ret = qcom_battmgr_uke_settings_read(battmgr, &before, true);
	if (ret)
		return ret;
	if (!before.enabled || before.start != 70 || before.end != 80)
		return -EOPNOTSUPP;
	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  props[i], 0);
		if (ret)
			return ret;
	}
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (ret)
		return ret;
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD ||
	    (online_reduction ? !battmgr->usb.online : battmgr->usb.online))
		return -ERANGE;
	/* The online exception cannot raise the existing ceiling: a fresh battery
	 * GET must already be at/above that exact enabled80-percent target.
	 * No new preference,feature-enable,current,CV or input-suspend request.
	 */
	if (online_reduction) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  BATT_CAPACITY, 0);
		if (ret)
			return ret;
		if (battmgr->status.percent < 80 || battmgr->status.percent > 100)
			return -ERANGE;
	}
	spin_lock_irqsave(&tx->lock, flags);
	if (!battmgr->service_up || tx->desynced || tx->suspended || tx->removing ||
	    before.instance != tx->instance_ns || before.generation != tx->generation ||
	    before.firmware != tx->firmware_generation || before.source != tx->source_generation ||
	    before.settings_generation != tx->settings_generation ||
	    ktime_get_boottime_ns() < began ||
	    ktime_get_boottime_ns() - began > 5ULL * NSEC_PER_SEC) {
		ret = -ESTALE;
	} else {
		battmgr->control.preconfigured_generation = before.generation;
		battmgr->control.preconfigured_settings_generation = before.settings_generation;
		battmgr->control.preconfigured_apply = true;
		battmgr->control.preconfigured_limit_attempted = true;
		battmgr->control.preconfigured_uncertain = true;
		ret = 0;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	ret = qcom_battmgr_request(battmgr, &limit, sizeof(limit));
	spin_lock_irqsave(&tx->lock, flags);
	battmgr->control.preconfigured_apply = false;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	if (online_reduction)
		dev_notice(battmgr->dev,
			   "existing 70/80 online request: SOC=%u, opaque %zu-byte reply, effect unverified\n",
			   battmgr->status.percent, battmgr->transaction.response_len);
	else
		dev_info(battmgr->dev, "existing 70/80 request: opaque %zu-byte reply, effect unverified\n",
			 battmgr->transaction.response_len);
	ret = qcom_battmgr_uke_settings_read(battmgr, &after, false);
	if (ret)
		return ret;
	if (!after.enabled || after.start != 70 || after.end != 80 ||
	    after.instance != before.instance || after.generation != before.generation ||
	    after.firmware != before.firmware || after.source != before.source ||
	    after.received_ns < began || after.received_ns - began > 5ULL * NSEC_PER_SEC)
		return -EREMOTEIO;
	/* Opaque reply plus unchanged settings cannot prove actuator success.
	 * Keep both fixed writers quarantined; physical validation is separate.
	 */
	return 0;
}

static int qcom_battmgr_uke_apply_existing_cap(struct qcom_battmgr *battmgr)
{
	return qcom_battmgr_uke_apply_existing_cap_scope(battmgr, false);
}

static ssize_t uke_charge_apply_existing_cap_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_apply_existing_cap(battmgr);
	mutex_unlock(&battmgr->lock);
	return ret ? ret : (ssize_t)count;
}
static struct device_attribute dev_attr_uke_charge_apply_existing_cap =
	__ATTR(uke_charge_apply_existing_cap, 0200, NULL, uke_charge_apply_existing_cap_store);

/* Explicit one-shot reapplication while above the existing cap. The same
 * request quarantine,correlated reply and same-epoch GET checks apply.
 * A successful return remains effect-unverified; there is no replay/undo.
 */
static ssize_t uke_charge_apply_existing_cap_online_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	ret = qcom_battmgr_uke_apply_existing_cap_scope(battmgr, true);
	mutex_unlock(&battmgr->lock);
	return ret ? ret : (ssize_t)count;
}
static struct device_attribute dev_attr_uke_charge_apply_existing_cap_online =
	__ATTR(uke_charge_apply_existing_cap_online, 0200, NULL,
	       uke_charge_apply_existing_cap_online_store);

static int qcom_battmgr_uke_control_split(const char *buf, size_t count,
					 char *data, size_t size, char **words, size_t capacity)
{
	char *cursor, *part;
	size_t n = 0;

	if (!count || count >= size || memchr(buf, 0, count))
		return -EINVAL;
	memcpy(data, buf, count);
	data[count] = 0;
	cursor = data;
	while ((part = strsep(&cursor, " \t\r\n"))) {
		if (!*part)
			continue;
		if (n == capacity)
			return -EINVAL;
		words[n++] = part;
	}
	return n;
}

static int qcom_battmgr_uke_control_words(const char *buf, size_t count,
					 char *data, size_t size, char **words, size_t needed)
{
	int n = qcom_battmgr_uke_control_split(buf, count, data, size, words, needed);

	return n == needed ? 0 : -EINVAL;
}

static ssize_t uke_charge_lease_store(struct device *dev, struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	unsigned long long instance, expires, reviewed;
	u32 generation, firmware, source, ack, usb, enable, standard, vmin, vmax, imax, resume;
	char data[640], *word[24];
	int tmin, tmax, external_min[3], external_max[3], ret = 0;
	unsigned int i;
	u64 now;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	mutex_lock(&battmgr->lock);
	now = ktime_get_boottime_ns();
	if (sysfs_streq(buf, "revoke")) {
		if (battmgr->control.owner && task_tgid(current) != battmgr->control.owner)
			ret = -EBUSY;
		else {
			put_pid(battmgr->control.owner);
			battmgr->control.owner = NULL;
			battmgr->control.expires_ns = 0;
		}
		goto out;
	}
	if (qcom_battmgr_uke_control_words(buf, count, data, sizeof(data), word, ARRAY_SIZE(word)) ||
	    strcmp(word[0], "2") || kstrtoull(word[1], 10, &instance) ||
	    kstrtou32(word[2], 10, &generation) || kstrtou32(word[3], 10, &firmware) ||
	    kstrtou32(word[4], 10, &source) || kstrtoull(word[5], 10, &expires) ||
	    kstrtou32(word[6], 10, &ack) || kstrtou32(word[7], 10, &usb) ||
	    kstrtou32(word[8], 10, &enable) || kstrtou32(word[9], 10, &standard) ||
	    kstrtoint(word[10], 10, &tmin) || kstrtoint(word[11], 10, &tmax) ||
	    kstrtou32(word[12], 10, &vmin) || kstrtou32(word[13], 10, &vmax) ||
	    kstrtou32(word[14], 10, &imax) || kstrtou32(word[15], 10, &resume) || resume >= 80 ||
	    strlen(word[16]) != 64 || strspn(word[16], "0123456789abcdef") != 64 ||
	    kstrtoull(word[17], 10, &reviewed) || !reviewed || reviewed > now ||
	    expires <= now || expires - now > UKE_CHARGE_LEASE_MAX_NS ||
	    ack < sizeof(struct pmic_glink_hdr) || ack > sizeof(struct qcom_battmgr_message) ||
	    usb == POWER_SUPPLY_USB_TYPE_UNKNOWN || usb > POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID ||
	    enable > 1 || standard > 1 || tmin >= tmax || !vmin || vmin >= vmax ||
	    vmax > INT_MAX || !imax || imax > INT_MAX) {
		ret = -EINVAL;
		goto out;
	}
	for (i = 0; i < ARRAY_SIZE(external_min); i++) {
		if (kstrtoint(word[18 + 2 * i], 10, &external_min[i]) ||
		    kstrtoint(word[19 + 2 * i], 10, &external_max[i]) ||
		    external_min[i] >= external_max[i]) {
			ret = -EINVAL;
			goto out;
		}
	}
	spin_lock_irqsave(&tx->lock, flags);
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) ||
	    battmgr->variant != QCOM_BATTMGR_UKE)
		ret = -EOPNOTSUPP;
	else if (reviewed <= battmgr->control.invalidation_ns ||
		 instance != tx->instance_ns || generation != tx->generation ||
		 firmware != tx->firmware_generation || source != tx->source_generation ||
		 !battmgr->service_up || tx->desynced || tx->suspended || tx->removing)
		ret = -ESTALE;
	else if (battmgr->control.owner && task_tgid(current) != battmgr->control.owner &&
		 now < battmgr->control.expires_ns)
		ret = -EBUSY;
	if (!ret) {
		if (task_tgid(current) != battmgr->control.owner ||
		    strcmp(battmgr->control.evidence, word[16]) ||
		    battmgr->control.instance_ns != instance ||
		    battmgr->control.firmware_generation != firmware ||
		    battmgr->control.source_generation != source) {
			battmgr->control.current_admitted = false;
			battmgr->control.current_verified = false;
			battmgr->control.verified = false;
		}
		put_pid(battmgr->control.owner);
		battmgr->control.owner = get_task_pid(current, PIDTYPE_TGID);
		battmgr->control.instance_ns = instance;
		battmgr->control.firmware_generation = firmware;
		battmgr->control.source_generation = source;
		battmgr->control.expires_ns = expires;
		battmgr->control.reviewed_ns = reviewed;
		battmgr->control.ack_bytes = ack;
		battmgr->control.usb_type = usb;
		battmgr->control.may_enable = enable;
		battmgr->control.standard_clients = standard;
		battmgr->control.temperature_min = tmin;
		battmgr->control.temperature_max = tmax;
		battmgr->control.voltage_min_uv = vmin;
		battmgr->control.voltage_max_uv = vmax;
		battmgr->control.current_abs_max_ua = imax;
		battmgr->control.fallback_start = resume;
		memcpy(battmgr->control.external_min, external_min, sizeof(external_min));
		memcpy(battmgr->control.external_max, external_max, sizeof(external_max));
		strscpy(battmgr->control.evidence, word[16], sizeof(battmgr->control.evidence));
	}
	spin_unlock_irqrestore(&tx->lock, flags);
out:
	mutex_unlock(&battmgr->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_lease);

static ssize_t uke_charge_thresholds_store(struct device *dev, struct device_attribute *attr,
					   const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	u32 start, end;
	char data[64], *word[2];
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (qcom_battmgr_uke_control_words(buf, count, data, sizeof(data), word, ARRAY_SIZE(word)) ||
	    kstrtou32(word[0], 10, &start) || kstrtou32(word[1], 10, &end))
		return -EINVAL;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_threshold_pair(battmgr, start, end, true);
	battmgr->control.last_error = ret;
	if (ret)
		battmgr->control.verified = false;
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_thresholds);

static ssize_t uke_charge_refresh_store(struct device *dev, struct device_attribute *attr,
					const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	mutex_lock(&battmgr->lock);
	battmgr->control.verified = false;
	battmgr->control.current_verified = false;
	ret = qcom_battmgr_uke_control_guard(battmgr);
	if (!ret)
		ret = qcom_battmgr_uke_threshold_read(battmgr);
	if (!ret && battmgr->control.current_admitted) {
		ret = qcom_battmgr_uke_current_read(battmgr);
		if (!ret)
			qcom_battmgr_uke_current_record(battmgr);
	}
	if (!ret)
		qcom_battmgr_uke_threshold_record(battmgr);
	if (!ret && !battmgr->control.verified)
		ret = -ESTALE;
	battmgr->control.last_error = ret;
	mutex_unlock(&battmgr->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_refresh);

static ssize_t uke_charge_current_profile_store(struct device *dev, struct device_attribute *attr,
					       const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_current_band bands[8];
	u32 minimum, maximum, budget, n;
	char data[1024], *word[38];
	unsigned int i;
	int words, ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT))
		return -EOPNOTSUPP;
	words = qcom_battmgr_uke_control_split(buf, count, data, sizeof(data), word, ARRAY_SIZE(word));
	if (words < 10 || strcmp(word[0], "1") || strlen(word[1]) != 64 ||
	    strspn(word[1], "0123456789abcdef") != 64 ||
	    kstrtou32(word[2], 10, &minimum) || kstrtou32(word[3], 10, &maximum) ||
	    kstrtou32(word[4], 10, &budget) || kstrtou32(word[5], 10, &n) ||
	    !n || n > ARRAY_SIZE(bands) || words != 6 + 4 * n ||
	    !minimum || minimum > maximum || maximum > INT_MAX ||
	    budget < minimum || budget > maximum)
		return -EINVAL;
	for (i = 0; i < n; i++) {
		struct qcom_battmgr_uke_current_band *b = &bands[i];

		if (kstrtos32(word[6 + 4 * i], 10, &b->min_temperature) ||
		    kstrtos32(word[7 + 4 * i], 10, &b->max_temperature) ||
		    kstrtou32(word[8 + 4 * i], 10, &b->current_max_ua) ||
		    kstrtou32(word[9 + 4 * i], 10, &b->voltage_max_uv) ||
		    b->min_temperature >= b->max_temperature ||
		    (i && b->min_temperature < bands[i - 1].max_temperature) ||
		    b->current_max_ua > maximum ||
		    (b->current_max_ua && b->current_max_ua < minimum))
			return -EINVAL;
	}
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_control_check(battmgr);
	if (!ret && task_tgid(current) != battmgr->control.owner)
		ret = -EBUSY;
	if (!ret && (strcmp(word[1], battmgr->control.evidence) ||
		     maximum > battmgr->control.current_abs_max_ua))
		ret = -EINVAL;
	for (i = 0; !ret && i < n; i++) {
		if (bands[i].min_temperature < battmgr->control.temperature_min ||
		    bands[i].max_temperature > battmgr->control.temperature_max ||
		    bands[i].voltage_max_uv <= battmgr->control.voltage_min_uv ||
		    bands[i].voltage_max_uv > battmgr->control.voltage_max_uv)
			ret = -EINVAL;
	}
	if (!ret) {
		memcpy(battmgr->control.bands, bands, n * sizeof(bands[0]));
		battmgr->control.band_count = n;
		battmgr->control.current_min_ua = minimum;
		battmgr->control.current_max_ua = maximum;
		battmgr->control.source_budget_ua = budget;
		battmgr->control.current_verified = false;
		battmgr->control.current_admitted = true;
	}
	mutex_unlock(&battmgr->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_current_profile);

static ssize_t uke_charge_current_ua_store(struct device *dev, struct device_attribute *attr,
					  const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	u32 value;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (kstrtou32(buf, 10, &value) || !value || value > INT_MAX)
		return -EINVAL;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_current_apply(battmgr, value);
	battmgr->control.last_error = ret;
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_current_ua);

#endif
