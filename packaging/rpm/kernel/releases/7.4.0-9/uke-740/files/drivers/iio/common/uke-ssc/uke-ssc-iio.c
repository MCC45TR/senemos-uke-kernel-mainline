// SPDX-License-Identifier: GPL-2.0-only
/* Uke firmware-owned SSC sensors. No AP bus probing or calibration writes.
 * QMI transaction dispatch follows Linux 7.3.1 qmi_interface.c:
 * Copyright (c) 2017, Linaro Ltd.
 */
#include <linux/capability.h>
#include <linux/completion.h>
#include <linux/device.h>
#include <linux/iio/buffer.h>
#include <linux/iio/buffer_impl.h>
#include <linux/iio/iio.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/uke-ssc-flicker.h>
#include <linux/input.h>
#include <linux/jiffies.h>
#include <linux/kstrtox.h>
#include <linux/ktz8866-uke.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/pid.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/soc/qcom/qmi.h>
#include <linux/spinlock.h>
#include <linux/sysfs.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <linux/timekeeping.h>
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
#include <asm/arch_timer.h>
#include <clocksource/arm_arch_timer.h>
#endif
#include "uke-ssc-protocol.h"
#include "uke-ssc-dual-light.h"

#define CREATE_TRACE_POINTS
#include <trace/events/uke_ssc.h>

#define SSC_SERVICE 400
#define SSC_TIMEOUT msecs_to_jiffies(5000)
#define SSC_COLOR_ZERO_GRACE msecs_to_jiffies(500)
#define SSC_QMI_REQUEST 0x20
#define SSC_QMI_REPORT_SMALL 0x21
#define SSC_QMI_REPORT_LARGE 0x22
#define SSC_REPORT_TYPE_LARGE 1
#define SSC_QMI_REPORT_MAX (UKE_SSC_MESSAGE_MAX + 16)
#include "uke-ssc-heading.h"

#define SSC_LEGACY_COUNT 14
#define SSC_SENSOR_COUNT 28
#define SSC_FLICKER_CHANNELS 7
#define SSC_FLICKER_WAVE_EVENT 769
#define SSC_FLICKER_WAVE_SCAN_INDEX 8
#define SSC_FLICKER_WAVE_SCAN_CHANNELS 6
#define SSC_FLICKER_WAVE_SCAN_VALUES 128
#define SSC_FLICKER_WAVE_SCALE 1000
#define SSC_SAMPLE_MAX UKE_SSC_VALUES_MAX
#define SSC_ACCEL_BATCH_NS (2 * NSEC_PER_MSEC)
#define SSC_QTIMER_FREQUENCY 19200000U

#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
static bool ssc_timestamp_trial;
module_param(ssc_timestamp_trial, bool, 0444);
MODULE_PARM_DESC(ssc_timestamp_trial, "Try acquisition timestamps on BOOTTIME gravity and game rotation buffers");
#endif
/* IIO repeat4 s64 elements require a 32-byte-aligned 64-byte scan. */
#define SSC_SCAN_MAX (SSC_SAMPLE_MAX + 1)
#define SSC_FRONT_LIGHT 3
#define SSC_REAR_LIGHT 4

/* Separate consumers of one SSC SUID, serialized by controller->control. */
enum ssc_stream_user {
	SSC_STREAM_DIRECT = 1U,
	SSC_STREAM_BUFFER = 2U,
	SSC_STREAM_DUAL = 4U,
	SSC_STREAM_HEADING_DIRECT = 8U,
	SSC_STREAM_HEADING_BUFFER = 16U,
	SSC_STREAM_FLICKER_CAMERA = 32U,
	SSC_STREAM_FEATURE = 64U,
	/* Auxiliary ownership is per SUID. Only ALS uses DUAL; only the
	 * distinct physical proximity SUID can use the input consumer.
	 */
	SSC_STREAM_INPUT = SSC_STREAM_DUAL,
};

enum ssc_kind { SSC_ACCEL, SSC_GYRO, SSC_MAG, SSC_LIGHT, SSC_PROXIMITY, SSC_SAR,
		SSC_TEMPERATURE, SSC_GRAVITY, SSC_QUATERNION, SSC_COLOR_TEMPERATURE,
		SSC_FLICKER, SSC_STEPS, SSC_ORIENT, SSC_TILT, SSC_SIGNIFICANT,
		SSC_PERSIST_MOTION, SSC_PERSIST_STILL,
		SSC_SCREEN_DOWN, SSC_EQM, SSC_AMD, SSC_MODE, SSC_MATRIX, SSC_DELTA };
struct ssc_description {
	const char *datatype, *api, *name;
	enum ssc_kind kind;
	enum iio_chan_type channel;
	unsigned int dimensions;
	u32 multiplier;
};
static const struct ssc_description ssc_descriptions[SSC_SENSOR_COUNT] = {
	{ "accel", "sns_accel.proto", "uke-ssc-accel", SSC_ACCEL, IIO_ACCEL, 3, 1000000 },
	{ "gyro", "sns_gyro.proto", "uke-ssc-gyro", SSC_GYRO, IIO_ANGL_VEL, 3, 1000000 },
	/* The sensor API uses microtesla; IIO's magnetic unit is gauss. */
	{ "mag", "sns_mag.proto", "uke-ssc-mag", SSC_MAG, IIO_MAGN, 3, 10000 },
	{ "ambient_light", "sns_ambient_light.proto", "uke-ssc-front-light", SSC_LIGHT, IIO_LIGHT, 2, 1000000 },
	{ "ambient_light_back", "sns_ambient_light.proto", "uke-ssc-rear-light", SSC_LIGHT, IIO_LIGHT, 2, 1000000 },
	{ "proximity", "sns_proximity.proto", "uke-ssc-proximity", SSC_PROXIMITY, IIO_PROXIMITY, 1, 1 },
	{ "sar", "sns_sar.proto", "uke-ssc-sar", SSC_SAR, IIO_PROXIMITY, 1, 1 },
	/* The physical sensor API uses Celsius; IIO temperature uses millicelsius. */
	{ "sensor_temperature", "sns_sensor_temperature.proto", "uke-ssc-sensor-temperature", SSC_TEMPERATURE, IIO_TEMP, 1, 1000 },
	/* One firmware stream supplies gravity XYZ, then linear acceleration XYZ. */
	{ "gravity", "sns_gravity.proto", "uke-ssc-gravity", SSC_GRAVITY, IIO_GRAVITY, 6, 1000000 },
	/* Firmware unit quaternions, XYZW; game_rv has no magnetic-north frame. */
	{ "rotv", "sns_rotv.proto", "uke-ssc-rotv", SSC_QUATERNION, IIO_ROT, 4, 1000000 },
	{ "game_rv", "sns_game_rv.proto", "uke-ssc-game-rv", SSC_QUATERNION, IIO_ROT, 4, 1000000 },
	{ "geomag_rv", "sns_geomag_rv.proto", "uke-ssc-geomag-rv", SSC_QUATERNION, IIO_ROT, 4, 1000000 },
	/* Uke reports one raw scalar in the standard on-change sensor event. */
	{ "cct_front", NULL, "uke-ssc-front-color", SSC_COLOR_TEMPERATURE, IIO_COUNT, 1, 1 },
	{ "flicker", NULL, "uke-ssc-flicker", SSC_FLICKER, IIO_COUNT,
	  SSC_FLICKER_CHANNELS, 1000000 },
	{ "sar_sensor", "sns_sar.proto", "uke-ssc-sar-sensor", SSC_SAR, IIO_PROXIMITY, 1, 1 },
	{ "sar_algo", "sns_sar.proto", "uke-ssc-sar-algo", SSC_SAR, IIO_PROXIMITY, 1, 1 },
	{ "pedometer", "sns_pedometer.proto", "uke-ssc-pedometer", SSC_STEPS, IIO_STEPS, 1, 1 },
	{ "device_orient", "sns_device_orient.proto",
	  "uke-ssc-device-orient", SSC_ORIENT, IIO_COUNT, 1, 1 },
	{ "tilt", "sns_tilt.proto", "uke-ssc-tilt", SSC_TILT, IIO_COUNT, 1, 1 },
	{ "sig_motion", "sns_sig_motion.proto",
	  "uke-ssc-sig-motion", SSC_SIGNIFICANT, IIO_COUNT, 1, 1 },
	{ "persist_motion_detect", "sns_persist_motion_detect.proto",
	  "uke-ssc-persist-motion", SSC_PERSIST_MOTION, IIO_COUNT, 1, 1 },
	{ "persist_stationary_detect", "sns_persist_stationary_detect.proto",
	  "uke-ssc-persist-still", SSC_PERSIST_STILL, IIO_COUNT, 1, 1 },
	{ "screen_down", "sns_screen_down.proto", "uke-ssc-screen-down", SSC_SCREEN_DOWN, IIO_COUNT, 2, 1 },
	{ "eqm", "sns_eqm.proto", "uke-ssc-eqm", SSC_EQM, IIO_COUNT, 16, 1 },
	{ "amd", "sns_amd.proto", "uke-ssc-amd", SSC_AMD, IIO_COUNT, 1, 1 },
	{ "device_mode", "sns_device_mode.proto", "uke-ssc-device-mode", SSC_MODE, IIO_COUNT, 9, 1 },
	{ "gyro_rot_matrix", "sns_gyro_rot_matrix.proto", "uke-ssc-gyro-matrix", SSC_MATRIX, IIO_COUNT, 9, 1 },
	{ "delta_angle", "sns_delta_angle.proto", "uke-ssc-delta-angle", SSC_DELTA, IIO_COUNT, 3, 1 },
};

static unsigned int ssc_sample_channels(const struct ssc_description *d)
{
	if (d->kind == SSC_SCREEN_DOWN)
		return UKE_SSC_VALUES_MAX;
	/* A tenth GRM word is preserved separately from the 3x3 ABI. */
	if (d->kind == SSC_MATRIX)
		return 10;
	if (d->kind >= SSC_SCREEN_DOWN)
		return d->dimensions;
	if (d->kind == SSC_FLICKER)
		return SSC_FLICKER_CHANNELS;
	return d->kind == SSC_QUATERNION ? 4 :
	       d->kind == SSC_GRAVITY ? 6 : d->dimensions == 3 ? 3 : 1;
}

/*
 * The largest IIO element is 128 samples of 32 bits. The IIO core
 * aligns the record up to its 512-byte width and inserts its timestamp
 * after the SSC ticks.
 */
union ssc_flicker_wave_scan {
	struct {
		s32 values[SSC_FLICKER_WAVE_SCAN_VALUES];
		u32 count;
		s32 hardware, clear_buffer;
		u32 status;
		u64 ticks;
		s64 camera_arrival;
	} fields;
	u8 storage[UKE_SSC_FLICKER_SCAN_BYTES];
};
static_assert(offsetof(union ssc_flicker_wave_scan, fields.camera_arrival) == 536);

struct ssc_stream_stats {
	u64 quality, malformed, tick, capture;
	u64 raw_drops, heading_drops;
	u64 staged, evicted;
	u64 retry, recovered, wide, future, expired;
};

struct ssc_controller;
struct ssc_sensor {
	struct ssc_controller *controller;
	struct device_node *node;
	u64 last_color_tick;
	bool color_zero, color_retried;
	const struct ssc_description *description;
	struct iio_dev *iio;
	struct input_dev *input;
	struct iio_dev *heading_iio;
	struct iio_chan_spec heading_channel[2];
	bool heading_registered, heading_buffered, heading_fault;
	struct ssc_stream_stats stats;
	bool input_registered, input_open;
	struct iio_chan_spec channel[SSC_FLICKER_CHANNELS + 1];
	union ssc_flicker_wave_scan *wave_scan;
	struct uke_ssc_flicker_sink *camera_flicker;
	u64 wave_ticks;
	bool waveform_buffer;
	struct uke_ssc_suid suid, amd_other;
	bool amd_pair, amd_retry;
	struct uke_ssc_attributes attributes;
	bool standard_sar;
	struct iio_mount_matrix mount_matrix;
	bool has_mount_matrix;
	struct completion metadata_done;
	wait_queue_head_t sample_wait;
	u64 revision, sample_epoch, sample_sequence, ticks;
	s64 last_acquisition_ns;
	bool use_arrival_time;
	bool timestamp_at_acquisition;
	s64 sample[SSC_SAMPLE_MAX];
	u32 rate;
	u32 requested_gyro_rate;
	u32 active_gyro_rate;
	u32 batch_us;
	unsigned int stream_users;
	int error;
	bool declared, have_suid, ready, registered, need_metadata, need_apply;
	bool buffered, stream_active, need_stop, buffer_fault;
};

struct ssc_endpoint {
	struct list_head list;
	struct sockaddr_qrtr address;
};

struct ssc_dual_light {
	struct iio_dev *iio;
	struct iio_chan_spec channel[2];
	struct device_node *lid_node;
	struct input_handler lid_handler;
	struct uke_ssc_light_pair pair;
	struct uke_front_history history;
	struct delayed_work dim_work;
	struct kernfs_node *rear_attr;
	s64 rear_notified;
	bool rear_seen;
	u64 epoch, lid_revision, front_floor_sequence;
	wait_queue_head_t sample_wait;
	u64 result_sequence;
	s64 result;
	int error;
	bool registered, handler_registered, connected;
	bool buffered, buffer_fault, reset_pending;
	bool direct, result_valid;
	bool lid_known, lid_closed, front_needs_fresh;
};

enum ssc_failure_stage {
	SSC_FAILURE_NONE, SSC_FAILURE_CLIENT, SSC_FAILURE_LOOKUP,
	SSC_FAILURE_ATTRIBUTES, SSC_FAILURE_REGISTRATION,
};

struct ssc_observation {
	unsigned int services, lookup_fault, suspended, connected;
	unsigned int declared, discovered, ready, registered;
	int last_error;
	enum ssc_failure_stage last_stage;
};

struct ssc_accel_batch {
	u64 generation, revision, sequence;
	u64 reader_start, stopped_ns;
	s64 y, z;
	pid_t reader;
	unsigned int next_axis;
};

/* One request at a time per controller. Keep at most one decoded report. */
struct ssc_pending_queue {
	struct {
		s64 value[SSC_SAMPLE_MAX];
		u64 ticks;
	} sample[UKE_SSC_EVENTS_MAX];
	u64 revision;
	unsigned int first, count;
};

static void ssc_pending_clear(struct ssc_pending_queue *q)
{
	if (q->count)
		memset(q, 0, sizeof(*q));
}

/* One gyro endpoint per controller. Reset observations on every start. */
struct ssc_gyro_delivery {
	struct uke_ssc_config config;
	u64 reports, samples, multi, bad_config;
	u32 peak;
};

struct ssc_controller {
	struct device *dev;
	struct qmi_handle lookup, client;
	struct workqueue_struct *workqueue;
	struct work_struct reconcile;
	/* All blocking requests and client release are serialized here. */
	struct mutex control;
	/* Callbacks never acquire control; invalidate before draining workers. */
	spinlock_t state;
	struct list_head endpoints;
	struct sockaddr_qrtr peer;
	struct ssc_sensor sensor[SSC_SENSOR_COUNT];
	struct ssc_dual_light dual;
	/* Protected by state, like the admitted samples. */
	struct ssc_accel_batch accel_batch;
	unsigned int endpoint_count;
	u64 generation, client_generation;
	u64 client_id;
	u16 pending_id;
	enum uke_ssc_command pending_command;
	struct ssc_sensor *pending_sensor;
	struct ssc_pending_queue staged;
	struct ssc_gyro_delivery gyro;
	/* Only one physical SX937x stream is registered per controller. */
	u32 sar_frame[UKE_SSC_VALUES_MAX];
	u64 sar_ticks;
	u32 sar_algo_frame[3];
	u64 sar_algo_ticks;
	bool removed, paused, client_open, client_known, pending, lookup_fault;
	/* Last discovery failure in this namespace generation; no payload data. */
	int last_discovery_error;
	enum ssc_failure_stage last_discovery_stage;
};

struct ssc_qmi_request {
	u32 length;
	u8 payload[UKE_SSC_REQUEST_MAX];
	u8 report_type_valid, report_type;
};
struct ssc_qmi_response {
	u8 result_valid;
	struct qmi_response_type_v01 result;
	u8 client_valid;
	u64 client;
	u8 error_valid;
	u32 error;
};
struct ssc_qmi_report {
	u8 client_valid;
	u64 client;
	u8 payload_valid;
	/* QMI_DATA_LEN uses u32 in memory even with a two-byte wire count. */
	u32 length;
	u8 payload[UKE_SSC_MESSAGE_MAX];
};

#define SSC_ELEM(t, n, s, a, tlv, structure, member) \
	{ .data_type = t, .elem_len = n, .elem_size = s, .array_type = a, \
	  .tlv_type = tlv, .offset = offsetof(structure, member) }
static const struct qmi_elem_info ssc_request_ei[] = {
	SSC_ELEM(QMI_DATA_LEN, 1, 2, NO_ARRAY, 1, struct ssc_qmi_request, length),
	SSC_ELEM(QMI_UNSIGNED_1_BYTE, UKE_SSC_REQUEST_MAX, 1, VAR_LEN_ARRAY, 1, struct ssc_qmi_request, payload),
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 0x10, struct ssc_qmi_request, report_type_valid),
	SSC_ELEM(QMI_UNSIGNED_1_BYTE, 1, 1, NO_ARRAY, 0x10, struct ssc_qmi_request, report_type),
	{ .data_type = QMI_EOTI },
};
static const struct qmi_elem_info ssc_response_ei[] = {
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 2, struct ssc_qmi_response, result_valid),
	{ .data_type = QMI_STRUCT, .elem_len = 1,
	  .elem_size = sizeof(struct qmi_response_type_v01), .array_type = NO_ARRAY,
	  .tlv_type = 2, .offset = offsetof(struct ssc_qmi_response, result),
	  .ei_array = qmi_response_type_v01_ei },
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 0x10, struct ssc_qmi_response, client_valid),
	SSC_ELEM(QMI_UNSIGNED_8_BYTE, 1, 8, NO_ARRAY, 0x10, struct ssc_qmi_response, client),
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 0x11, struct ssc_qmi_response, error_valid),
	SSC_ELEM(QMI_UNSIGNED_4_BYTE, 1, 4, NO_ARRAY, 0x11, struct ssc_qmi_response, error),
	{ .data_type = QMI_EOTI },
};
static const struct qmi_elem_info ssc_report_ei[] = {
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 1, struct ssc_qmi_report, client_valid),
	SSC_ELEM(QMI_UNSIGNED_8_BYTE, 1, 8, NO_ARRAY, 1, struct ssc_qmi_report, client),
	SSC_ELEM(QMI_OPT_FLAG, 1, 1, NO_ARRAY, 2, struct ssc_qmi_report, payload_valid),
	SSC_ELEM(QMI_DATA_LEN, 1, 2, NO_ARRAY, 2, struct ssc_qmi_report, length),
	SSC_ELEM(QMI_UNSIGNED_1_BYTE, UKE_SSC_MESSAGE_MAX, 1, VAR_LEN_ARRAY, 2, struct ssc_qmi_report, payload),
	{ .data_type = QMI_EOTI },
};

static bool ssc_uid_equal(struct uke_ssc_suid a, struct uke_ssc_suid b)
{
	return a.low == b.low && a.high == b.high;
}

/* SSC may announce the two AMD providers in either order. */
static bool ssc_same_pair(struct uke_ssc_suid active, struct uke_ssc_suid other,
			  const struct uke_ssc_suids *ids)
{
	return ids->count == 2 &&
	       ((ssc_uid_equal(active, ids->suid[0]) && ssc_uid_equal(other, ids->suid[1])) ||
		(ssc_uid_equal(active, ids->suid[1]) && ssc_uid_equal(other, ids->suid[0])));
}

static bool ssc_current(struct ssc_controller *c)
{
	return !c->removed && !c->paused && !c->lookup_fault && c->client_open &&
	       c->endpoint_count == 1 && c->client_generation == c->generation;
}

static void ssc_observe(struct ssc_controller *c, struct ssc_observation *out)
{
	unsigned long flags;
	unsigned int i;

	*out = (struct ssc_observation){};
	spin_lock_irqsave(&c->state, flags);
	out->services = c->endpoint_count;
	out->lookup_fault = c->lookup_fault;
	out->suspended = c->paused;
	out->connected = ssc_current(c);
	out->last_error = c->last_discovery_error;
	out->last_stage = c->last_discovery_stage;
	for (i = 0; i < SSC_LEGACY_COUNT; i++) {
		const struct ssc_sensor *s = &c->sensor[i];

		if (!s->declared)
			continue;
		out->declared++;
		out->registered += s->registered;
		if (out->connected) {
			out->discovered += s->have_suid;
			out->ready += s->ready;
		}
	}
	spin_unlock_irqrestore(&c->state, flags);
}

static void ssc_record_failure(struct ssc_controller *c, u64 generation,
			       enum ssc_failure_stage stage, int error)
{
	unsigned long flags;

	if (error >= 0)
		return;
	spin_lock_irqsave(&c->state, flags);
	if (!c->removed && c->generation == generation) {
		c->last_discovery_error = error;
		c->last_discovery_stage = stage;
	}
	spin_unlock_irqrestore(&c->state, flags);
}

static const char *ssc_failure_name(enum ssc_failure_stage stage)
{
	switch (stage) {
	case SSC_FAILURE_NONE: return "none";
	case SSC_FAILURE_CLIENT: return "client";
	case SSC_FAILURE_LOOKUP: return "lookup";
	case SSC_FAILURE_ATTRIBUTES: return "attributes";
	case SSC_FAILURE_REGISTRATION: return "registration";
	default: return "unknown";
	}
}

#define SSC_OBSERVATION_ATTRIBUTE(name, member, format) \
static ssize_t name##_show(struct device *dev, struct device_attribute *attr, char *buf) \
{ \
	struct ssc_observation snapshot; \
	ssc_observe(dev_get_drvdata(dev), &snapshot); \
	return sysfs_emit(buf, format "\n", snapshot.member); \
} \
static DEVICE_ATTR_RO(name)

SSC_OBSERVATION_ATTRIBUTE(ssc_service_count, services, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_lookup_fault, lookup_fault, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_suspended, suspended, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_client_connected, connected, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_declared_sensors, declared, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_discovered_sensors, discovered, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_ready_sensors, ready, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_registered_sensors, registered, "%u");
SSC_OBSERVATION_ATTRIBUTE(ssc_last_error, last_error, "%d");

static ssize_t ssc_last_error_stage_show(struct device *dev,
				       struct device_attribute *attr, char *buf)
{
	struct ssc_observation snapshot;

	ssc_observe(dev_get_drvdata(dev), &snapshot);
	return sysfs_emit(buf, "%s\n", ssc_failure_name(snapshot.last_stage));
}
static DEVICE_ATTR_RO(ssc_last_error_stage);

/* Root-only diagnostic. Reading does not start a stream or contact firmware.
 * The reference brackets the Linux architectural counter with BOOTTIME.
 * It does not admit a shared SSC epoch, rate, frame or acquisition timestamp.
 */
static ssize_t ssc_time_reference_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	struct {
		u64 ticks, sequence;
		bool valid, active;
	} sample[SSC_LEGACY_COUNT] = {};
	u64 generation, counter = 0, before = 0, after = 0;
	u32 frequency = 0;
	unsigned long flags;
	unsigned int i;
	bool connected, available = false;
	ssize_t n;

	spin_lock_irqsave(&c->state, flags);
	generation = c->generation;
	connected = ssc_current(c);
	if (connected) {
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
		frequency = arch_timer_get_cntfrq();
		before = ktime_get_boottime_ns();
		counter = arch_timer_read_counter();
		after = ktime_get_boottime_ns();
		available = frequency && counter && after >= before;
#endif
		for (i = 0; i < SSC_LEGACY_COUNT; i++) {
			const struct ssc_sensor *s = &c->sensor[i];

			if (!s->declared || !s->ready || !s->registered || s->error ||
			    !s->ticks || !s->sample_sequence)
				continue;
			sample[i].valid = true;
			sample[i].active = s->stream_active;
			sample[i].ticks = s->ticks;
			sample[i].sequence = s->sample_sequence;
		}
	}
	spin_unlock_irqrestore(&c->state, flags);
	n = sysfs_emit(buf,
		"schema=1 admitted=0 generation=%llu connected=%u reference_available=%u "
		"cntfrq_hz=%u linux_arch_counter=%llu boottime_before_ns=%llu "
		"boottime_after_ns=%llu sensor_count=%u\n",
		(unsigned long long)generation, connected, available, frequency,
		(unsigned long long)counter, (unsigned long long)before,
		(unsigned long long)after, SSC_LEGACY_COUNT);
	for (i = 0; i < SSC_LEGACY_COUNT; i++)
		n += sysfs_emit_at(buf, n,
			"sensor=%u cached_valid=%u stream_active=%u sequence=%llu sensor_ticks=%llu\n",
			i, sample[i].valid, sample[i].active,
			(unsigned long long)sample[i].sequence,
			(unsigned long long)sample[i].ticks);
	return n;
}
static DEVICE_ATTR(ssc_time_reference, 0400, ssc_time_reference_show, NULL);

static ssize_t ssc_features_show(struct device *, struct device_attribute *, char *);
static ssize_t ssc_features_store(struct device *, struct device_attribute *, const char *, size_t);
static ssize_t ssc_feature_samples_show(struct device *, struct device_attribute *, char *);
static ssize_t ssc_algorithms_show(struct device *, struct device_attribute *, char *);
static ssize_t ssc_algorithm_samples_show(struct device *, struct device_attribute *, char *);
static struct device_attribute dev_attr_ssc_algorithms =
	__ATTR(ssc_algorithms, 0644, ssc_algorithms_show, ssc_features_store);
static DEVICE_ATTR_ADMIN_RO(ssc_algorithm_samples);
static struct device_attribute dev_attr_ssc_screen_down_frame =
	__ATTR(ssc_screen_down_frame, 0400, ssc_algorithm_samples_show, NULL);
static struct device_attribute dev_attr_ssc_gyro_rotation_frame =
	__ATTR(ssc_gyro_rotation_frame, 0400, ssc_algorithm_samples_show, NULL);
static DEVICE_ATTR_RW(ssc_features);
static DEVICE_ATTR_ADMIN_RO(ssc_feature_samples);
static ssize_t ssc_sar_frame_show(struct device *, struct device_attribute *, char *);
static DEVICE_ATTR_ADMIN_RO(ssc_sar_frame);
static ssize_t ssc_sar_algo_frame_show(struct device *, struct device_attribute *, char *);
static DEVICE_ATTR_ADMIN_RO(ssc_sar_algo_frame);

static struct attribute *ssc_observation_attrs[] = {
	&dev_attr_ssc_features.attr,
	&dev_attr_ssc_algorithms.attr,
	&dev_attr_ssc_algorithm_samples.attr,
	&dev_attr_ssc_screen_down_frame.attr,
	&dev_attr_ssc_gyro_rotation_frame.attr,
	&dev_attr_ssc_feature_samples.attr,
	&dev_attr_ssc_sar_frame.attr,
	&dev_attr_ssc_sar_algo_frame.attr,
	&dev_attr_ssc_service_count.attr,
	&dev_attr_ssc_lookup_fault.attr,
	&dev_attr_ssc_suspended.attr,
	&dev_attr_ssc_client_connected.attr,
	&dev_attr_ssc_declared_sensors.attr,
	&dev_attr_ssc_discovered_sensors.attr,
	&dev_attr_ssc_ready_sensors.attr,
	&dev_attr_ssc_registered_sensors.attr,
	&dev_attr_ssc_last_error.attr,
	&dev_attr_ssc_last_error_stage.attr,
	&dev_attr_ssc_time_reference.attr,
	NULL,
};
ATTRIBUTE_GROUPS(ssc_observation);
#undef SSC_OBSERVATION_ATTRIBUTE

static void ssc_schedule_locked(struct ssc_controller *c)
{
	if (!c->removed && !c->paused)
		queue_work(c->workqueue, &c->reconcile);
}

static void ssc_dual_reset_locked(struct ssc_controller *c, int error)
{
	struct ssc_dual_light *d = &c->dual;

	if (error == -ENOTCONN || error == -EREMOTEIO) {
		d->history = (struct uke_front_history){};
		d->rear_seen = false;
	}
	uke_ssc_light_end(&d->pair);
	d->reset_pending = true;
	d->result_valid = false;
	d->result = 0;
	d->error = error;
	wake_up_all(&d->sample_wait);
}

static void ssc_sample_invalidate_locked(struct ssc_sensor *s)
{
	lockdep_assert_held(&s->controller->state);
	s->sample_epoch++;
	if (s->description && !strcmp(s->description->datatype, "sar_sensor"))
		s->controller->sar_ticks = 0;
	if (s->description && !strcmp(s->description->datatype, "sar_algo"))
		s->controller->sar_algo_ticks = 0;
	if (s->camera_flicker)
		s->camera_flicker->publish(s->camera_flicker, NULL);
	wake_up_all(&s->sample_wait);
}

static void ssc_invalidate_locked(struct ssc_controller *c)
{
	unsigned int i;

	c->generation++;
	c->accel_batch.next_axis = 0;
	c->last_discovery_error = 0;
	c->last_discovery_stage = SSC_FAILURE_NONE;
	ssc_pending_clear(&c->staged);
	ssc_dual_reset_locked(c, -ENOTCONN);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		s->ready = false;
		s->stream_active = false;
		s->error = -ENOTCONN;
		s->ticks = s->wave_ticks = 0;
		s->last_color_tick = 0;
		s->color_retried = false;
		memset(s->sample, 0, sizeof(s->sample));
		complete_all(&s->metadata_done);
		ssc_sample_invalidate_locked(s);
	}
}

static int ssc_new_server(struct qmi_handle *qmi, struct qmi_service *service)
{
	struct ssc_controller *c = container_of(qmi, struct ssc_controller, lookup);
	struct ssc_endpoint *endpoint;
	unsigned long flags;

	if (service->service != SSC_SERVICE || service->version != 1 || service->instance != 0 ||
	    !service->node || !service->port || service->port == QRTR_PORT_CTRL)
		return -ENODEV;
	endpoint = kzalloc(sizeof(*endpoint), GFP_KERNEL);
	if (!endpoint) {
		spin_lock_irqsave(&c->state, flags);
		/* An untracked endpoint cannot be treated as proof of uniqueness. */
		c->lookup_fault = true;
		ssc_invalidate_locked(c);
		ssc_schedule_locked(c);
		spin_unlock_irqrestore(&c->state, flags);
		return -ENOMEM;
	}
	endpoint->address = (struct sockaddr_qrtr){ AF_QIPCRTR, service->node, service->port };
	service->priv = endpoint;
	spin_lock_irqsave(&c->state, flags);
	list_add_tail(&endpoint->list, &c->endpoints);
	c->endpoint_count++;
	ssc_invalidate_locked(c);
	ssc_schedule_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
	return 0;
}

static void ssc_del_server(struct qmi_handle *qmi, struct qmi_service *service)
{
	struct ssc_controller *c = container_of(qmi, struct ssc_controller, lookup);
	struct ssc_endpoint *endpoint = service->priv;
	unsigned long flags;

	if (!endpoint)
		return;
	spin_lock_irqsave(&c->state, flags);
	list_del(&endpoint->list);
	c->endpoint_count--;
	ssc_invalidate_locked(c);
	ssc_schedule_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
	service->priv = NULL;
	kfree(endpoint);
}

static void ssc_client_reset(struct qmi_handle *qmi)
{
	struct ssc_controller *c = container_of(qmi, struct ssc_controller, client);
	unsigned long flags;

	spin_lock_irqsave(&c->state, flags);
	ssc_invalidate_locked(c);
	ssc_schedule_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
}

static void ssc_dual_feed_locked(struct ssc_sensor *s);
static void ssc_proximity_feed_locked(struct ssc_sensor *s);
static void ssc_heading_feed_locked(struct ssc_sensor *s);

#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
static s64 ssc_qtimer_to_boottime(u32 frequency, u64 before, u64 after,
				 u64 counter, u64 ticks, s64 previous)
{
	u64 age, stamp;

	if (frequency != SSC_QTIMER_FREQUENCY || !before || after < before ||
	    after - before > 10 * NSEC_PER_USEC || !ticks ||
	    counter < ticks || counter - ticks > frequency / 10)
		return 0;

	age = div_u64((counter - ticks) * NSEC_PER_SEC, frequency);
	stamp = before + (after - before) / 2;
	if (stamp <= age || stamp - age > S64_MAX || (s64)(stamp - age) <= previous)
		return 0;
	return stamp - age;
}

static s64 ssc_acquisition_timestamp(struct ssc_sensor *s, u64 ticks)
{
	u64 before, after, counter;
	s64 stamp;
	bool retried = false;
	u32 frequency = arch_timer_get_cntfrq();

	before = ktime_get_boottime_ns();
	counter = arch_timer_read_counter();
	after = ktime_get_boottime_ns();
	/*
	 * Retry only the local clock correlation. The original device tick
	 * must already have been within the admissible age range. Do not
	 * retry the sample, wait for data, or extend the timing limits.
	 */
	if (unlikely(after > before && after - before > 10 * NSEC_PER_USEC &&
		     before && frequency == SSC_QTIMER_FREQUENCY && ticks &&
		     ticks <= counter && counter - ticks <= frequency / 10)) {
		u64 first_counter = counter;
		u64 first_after = after;

		s->stats.retry++;
		before = ktime_get_boottime_ns();
		counter = arch_timer_read_counter();
		after = ktime_get_boottime_ns();
		if (before < first_after || counter < first_counter)
			return 0;
		retried = true;
	}
	stamp = ssc_qtimer_to_boottime(frequency, before, after, counter, ticks,
				      s->last_acquisition_ns);
	if (stamp) {
		if (retried)
			s->stats.recovered++;
		s->last_acquisition_ns = stamp;
	} else if (ticks > counter) {
		s->stats.future++;
	} else if (frequency == SSC_QTIMER_FREQUENCY && counter - ticks > frequency / 10) {
		s->stats.expired++;
	} else if (after >= before && after - before > 10 * NSEC_PER_USEC) {
		s->stats.wide++;
	}
	return stamp;
}
#endif

/* The admitted streaming buffer and its clock are stable under c->state. */
static s64 ssc_iio_timestamp(struct ssc_sensor *s, u64 ticks)
{
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
	s64 stamp;

	/* Explicit acquisition mode drops scans without a valid capture time. */
	if (s->timestamp_at_acquisition)
		return ssc_acquisition_timestamp(s, ticks);

	if (ssc_timestamp_trial && !s->use_arrival_time &&
	    s->attributes.stream_type == 0 &&
	    (s->description->kind == SSC_GRAVITY ||
	     !strcmp(s->description->datatype, "game_rv")) &&
	    iio_device_get_clock(s->iio) == CLOCK_BOOTTIME) {
		stamp = ssc_acquisition_timestamp(s, ticks);
		if (stamp)
			return stamp;
		/* Returning to acquisition time could date the next scan before
		 * the fallback scan. Keep arrival time until the buffer is reopened.
		 */
		s->use_arrival_time = true;
	}
#endif
	return iio_get_time_ns(s->iio);
}

/* Reject impossible capture times before they displace a valid sample. */
static bool ssc_pending_time_valid(struct ssc_sensor *s, u64 ticks)
{
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
	if (s->buffered && s->timestamp_at_acquisition &&
	    (!ticks || ticks > arch_timer_read_counter())) {
		if (ticks)
			s->stats.future++;
		s->stats.capture++;
		return false;
	}
#endif
	return true;
}

static void ssc_fault_buffers(struct ssc_sensor *s)
{
	s->buffer_fault |= s->buffered;
	s->heading_fault |= s->heading_buffered;
}

/* The caller holds c->state; values have passed the sensor's exact API decoder. */
static void ssc_publish_locked(struct ssc_sensor *s, const s64 value[SSC_SAMPLE_MAX], u64 ticks)
{
	bool push = s->buffered && !s->buffer_fault && s->registered && !s->waveform_buffer;
	s64 timestamp = 0;

	if (!ssc_current(s->controller) || !s->ready || !s->stream_active ||
	    !ticks || (s->ticks && ticks <= s->ticks))
		return;
	if (s->description->kind == SSC_COLOR_TEMPERATURE) {
		if (ticks <= s->last_color_tick)
			return;
		s->last_color_tick = ticks;
		s->color_retried = false;
	}
	/* A rejected future tick must not suppress later valid reports. */
	if (push) {
		timestamp = ssc_iio_timestamp(s, ticks);
		if (!timestamp && s->timestamp_at_acquisition) {
			s->stats.capture++;
			return;
		}
	}
	s->ticks = ticks;
	memset(s->sample, 0, sizeof(s->sample));
	memcpy(s->sample, value, ssc_sample_channels(s->description) * sizeof(*value));
	s->sample_sequence++;
	s->error = 0;
	/* Retain a consumed single-output result until explicitly disarmed. */
	if (s->description->kind >= SSC_SIGNIFICANT && s->description->kind < SSC_SCREEN_DOWN)
		s->stream_active = false;
	if (push) {
		s64 scan[SSC_SCAN_MAX] = {};

		memcpy(scan, s->sample, sizeof(s->sample));
		if (iio_push_to_buffers_with_ts(s->iio, scan, sizeof(scan), timestamp))
			s->stats.raw_drops++;
	}
	wake_up_all(&s->sample_wait);
	ssc_dual_feed_locked(s);
	ssc_proximity_feed_locked(s);
	ssc_heading_feed_locked(s);
	/* Coalesce acquisition events in the existing serialized worker. It
	 * performs no new request when the demanded streams are unchanged.
	 */
	if ((s == &s->controller->sensor[SSC_FRONT_LIGHT] ||
	     s == &s->controller->sensor[SSC_REAR_LIGHT]) &&
	    (s->controller->dual.direct || s->controller->dual.buffered) &&
	    s->controller->dual.reset_pending && !s->controller->dual.buffer_fault)
		ssc_schedule_locked(s->controller);
}

static void ssc_stage_locked(struct ssc_sensor *s, const s64 *value, u64 ticks)
{
	struct ssc_pending_queue *q = &s->controller->staged;
	unsigned int slot, depth = 1;

	if (q->revision != s->revision)
		ssc_pending_clear(q);
	slot = (q->first + q->count) % UKE_SSC_EVENTS_MAX;
	if (q->count && ticks <= q->sample[(slot + UKE_SSC_EVENTS_MAX - 1) %
					    UKE_SSC_EVENTS_MAX].ticks) {
		s->stats.tick++;
		return;
	}
	if (!ssc_pending_time_valid(s, ticks))
		return;

	/* Only explicit capture timestamps preserve time across a burst.
	 * The active IIO buffer keeps its watermark until disabled.
	 */
	if (s->buffered && s->timestamp_at_acquisition && !s->attributes.stream_type &&
	    s->iio->buffer->batch_reads)
		depth = clamp_t(unsigned int, s->batch_us ? s->iio->buffer->length :
				s->iio->buffer->watermark, 1, UKE_SSC_EVENTS_MAX);
	if (q->count == depth) {
		q->first = (q->first + 1) % UKE_SSC_EVENTS_MAX;
		if (depth > 1)
			s->stats.evicted++;
	} else {
		q->count++;
	}
	memcpy(q->sample[slot].value, value, sizeof(q->sample[slot].value));
	q->sample[slot].ticks = ticks;
	q->revision = s->revision;
	if (depth > 1)
		s->stats.staged++;
}

static void ssc_commit_locked(struct ssc_sensor *s)
{
	struct ssc_pending_queue *q = &s->controller->staged;
	unsigned int i;

	if (q->revision != s->revision)
		return;
	for (i = 0; i < q->count; i++) {
		unsigned int slot = (q->first + i) % UKE_SSC_EVENTS_MAX;

		ssc_publish_locked(s, q->sample[slot].value, q->sample[slot].ticks);
	}
}

static void ssc_response(struct qmi_handle *qmi, struct sockaddr_qrtr *peer,
			 struct qmi_txn *txn, const void *decoded)
{
	struct ssc_controller *c = container_of(qmi, struct ssc_controller, client);
	const struct ssc_qmi_response *response = decoded;
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&c->state, flags);
	if (peer->sq_node != c->peer.sq_node || peer->sq_port != c->peer.sq_port ||
	    !c->pending || txn->id != c->pending_id) {
		spin_unlock_irqrestore(&c->state, flags);
		return;
	}
	if (!ssc_current(c))
		ret = -ENOTCONN;
	else if (!response->result_valid || response->result.result || response->result.error ||
		 !response->client_valid || (response->error_valid && response->error) ||
		 (c->client_known && response->client != c->client_id))
		ret = -EREMOTEIO;
	else {
		c->client_id = response->client;
		c->client_known = true;
		if (c->pending_sensor && (c->pending_command == UKE_SSC_STREAM ||
					 c->pending_command == UKE_SSC_ON_CHANGE)) {
			struct ssc_sensor *s = c->pending_sensor;

			s->stream_active = true;
			ssc_commit_locked(s);
		}
	}
	/* A refused acknowledgement must never publish a staged indication. */
	ssc_pending_clear(&c->staged);
	spin_unlock_irqrestore(&c->state, flags);
	/* The QMI helper owns txn->lock while invoking this response handler. */
	txn->result = ret;
	complete(&txn->completion);
}

static int ssc_request(struct ssc_controller *c, struct ssc_sensor *sensor,
			 enum uke_ssc_command command, struct uke_ssc_suid uid,
			 const char *datatype, u32 rate, u32 batch_us)
{
	/* Match the documented QMI Control selector used by the working SSC route. */
	struct ssc_qmi_request request = {
		.report_type_valid = 1, .report_type = SSC_REPORT_TYPE_LARGE,
	};
	struct qmi_txn txn;
	size_t bytes;
	unsigned long flags;
	int ret;

	lockdep_assert_held(&c->control);
	spin_lock_irqsave(&c->state, flags);
	ret = ssc_current(c) ? 0 : -ENOTCONN;
	spin_unlock_irqrestore(&c->state, flags);
	if (ret)
		return ret;
	ret = uke_ssc_encode_timed_request(command, uid, datatype, rate, batch_us,
					  request.payload, sizeof(request.payload), &bytes);
	if (ret)
		return ret;
	request.length = bytes;
	ret = qmi_txn_init(&c->client, &txn, NULL, NULL);
	/* Success returns the allocated transaction ID, including positive IDs. */
	if (ret < 0)
		return ret;
	spin_lock_irqsave(&c->state, flags);
	if (!ssc_current(c)) {
		spin_unlock_irqrestore(&c->state, flags);
		qmi_txn_cancel(&txn);
		return -ENOTCONN;
	}
	c->pending = true;
	c->pending_id = txn.id;
	c->pending_command = command;
	c->pending_sensor = sensor;
	ssc_pending_clear(&c->staged);
	spin_unlock_irqrestore(&c->state, flags);
	ret = qmi_send_request(&c->client, &c->peer, &txn, SSC_QMI_REQUEST,
			       UKE_SSC_REQUEST_MAX + 9, ssc_request_ei, &request);
	if (ret)
		qmi_txn_cancel(&txn);
	else
		ret = qmi_txn_wait(&txn, SSC_TIMEOUT);
	spin_lock_irqsave(&c->state, flags);
	c->pending = false;
	c->pending_sensor = NULL;
	ssc_pending_clear(&c->staged);
	if (!ssc_current(c))
		ret = -ENOTCONN;
	spin_unlock_irqrestore(&c->state, flags);
	return ret;
}

static u32 ssc_rate(const struct uke_ssc_attributes *attributes)
{
	u32 rate = 0;
	unsigned int i;

	/* Prefer an advertised rate of at least 10 Hz; retain slower-only devices. */
	for (i = 0; i < attributes->rate_count; i++)
		if (!rate || (rate < 0x41200000U && attributes->rate[i] > rate) ||
		    (rate >= 0x41200000U && attributes->rate[i] >= 0x41200000U && attributes->rate[i] < rate))
			rate = attributes->rate[i];
	return rate;
}

static u32 ssc_configured_rate(const struct ssc_sensor *s)
{
	return s->requested_gyro_rate ?: s->rate;
}

/* The two scalar events are a single canonical field 1 varint. */
static int ssc_feature_event(enum ssc_kind kind, const struct uke_ssc_event *event, s64 *out)
{
	struct uke_ssc_view p = event->payload;
	u32 message = event->message, value = 0;
	unsigned int i;

	switch (kind) {
	case SSC_STEPS:
		if (message != 775 && message != 1028)
			return -ENOMSG;
		break;
	case SSC_ORIENT:
		if (message != 776)
			return -ENOMSG;
		break;
	case SSC_TILT:
	case SSC_SIGNIFICANT:
	case SSC_PERSIST_MOTION:
	case SSC_PERSIST_STILL:
		if (message != (kind == SSC_TILT ? 774 : kind == SSC_SIGNIFICANT ? 772 :
				kind == SSC_PERSIST_MOTION ? 769 : 770))
			return -ENOMSG;
		if (p.size)
			return -EBADMSG;
		*out = 1;
		return 0;
	default:
		return -ENOMSG;
	}
	if (p.size < 2 || p.size > 6 || p.data[0] != 8)
		return -EBADMSG;
	for (i = 1; i < p.size; i++) {
		u8 b = p.data[i];

		if ((i == 5 && b > 15) || (!!(b & 128) != (i + 1 < p.size)) ||
		    (i > 1 && !b))
			return -EBADMSG;
		value |= (u32)(b & 127) << (7 * (i - 1));
	}
	if (kind == SSC_ORIENT && value > 3)
		return -ERANGE;
	*out = value;
	return 0;
}

/*
 * The fitted SX937x has a standard 16-float report in addition to the
 * advertised SAR API. The on-change detector sends three floats.
 * Report the first raw integer without assigning a proximity polarity.
 */
static bool ssc_sar_physical(const struct ssc_sensor *s)
{
	return s->description->kind == SSC_SAR && s->attributes.physical &&
	       !s->attributes.stream_type && !strcmp(s->description->datatype, "sar_sensor") &&
	       !strcmp(s->attributes.name, "semtech_sx937x_0");
}

static int ssc_sar_standard(struct ssc_sensor *s, const struct uke_ssc_event *event,
			    s64 *value)
{
	struct uke_ssc_sample sample;
	unsigned int exponent;
	s64 raw;
	int ret;

	if (event->message != 1025 || (!s->standard_sar && !ssc_sar_physical(s)))
		return -ENOMSG;
	ret = uke_ssc_decode_sample(event->payload, s->standard_sar ? 3 : 16, &sample);
	if (ret || !sample.status)
		return ret ? ret : -EAGAIN;

	/* Reject fractional codes before conversion, including subnormals. */
	exponent = (sample.value[0] >> 23) & 255;
	if ((sample.value[0] & 0x7fffffff) &&
	    (exponent < 127 || (exponent < 150 &&
	     (sample.value[0] & ((1U << (150 - exponent)) - 1)))))
		return -ERANGE;
	if (uke_ssc_fixed(sample.value[0], 1, &raw) || raw < INT_MIN || raw > INT_MAX)
		return -ERANGE;
	if (s->standard_sar) {
		memcpy(s->controller->sar_algo_frame, sample.value,
		       sizeof(s->controller->sar_algo_frame));
		s->controller->sar_algo_ticks = event->ticks;
	} else {
		memcpy(s->controller->sar_frame, sample.value, sizeof(sample.value));
		s->controller->sar_ticks = event->ticks;
	}
	*value = raw;
	return 0;
}

/*
 * Uke QSH decodes screen_down and eqm as standard sensor vectors.
 * Do not treat an EQM descriptor as sixteen independent scalar events.
 * Expose raw finite words without interpreting vendor units.
 */
static int ssc_algorithm_event(const struct ssc_description *d,
			       const struct uke_ssc_event *event, s64 *out)
{
	struct uke_ssc_view p = event->payload;
	struct uke_ssc_sample sample;
	unsigned int i;
	u32 id;
	int ret;

	switch (d->kind) {
	case SSC_AMD:
		if (event->message != 772)
			return -ENOMSG;
		if (p.size != 2 || p.data[0] != 8 || p.data[1] > 2)
			return -EBADMSG;
		out[0] = p.data[1];
		return 0;
	case SSC_MODE:
		if (event->message != 772)
			return -ENOMSG;
		if (!p.size || p.size % 6 || p.size > 54)
			return -EBADMSG;
		/* Repeated mode_spec. Absent modes differ from inactive modes. */
		for (i = 0; i < 9; i++)
			out[i] = 0xffffffffU;
		for (i = 0; i < p.size; i += 6) {
			const u8 *m = p.data + i;

			if (m[0] != 10 || m[1] != 4 || m[2] != 8 || m[4] != 16 ||
			    m[3] > 8 || m[5] > 2 || out[m[3]] != 0xffffffffU)
				return -EBADMSG;
			out[m[3]] = m[5];
		}
		return 0;
	case SSC_SCREEN_DOWN:
		id = 1025;
		break;
	case SSC_EQM:
		id = 1058;
		break;
	case SSC_MATRIX:
		id = 1024;
		break;
	default:
		return -ENOMSG;
	}
	if (event->message != id)
		return -ENOMSG;
	/* On Uke the rotation matrix may be followed by one private
	 * scalar in the same packed vector. Validate the complete report.
	 */
	ret = uke_ssc_decode_sample(p, 0, &sample);
	if (ret)
		return ret;
	if (d->kind == SSC_MATRIX) {
		if (sample.count != 9 && sample.count != 10)
			return -EBADMSG;
		/* A negative s64 cannot be a zero-extended raw u32. */
		if (sample.count == 9)
			out[9] = -1;
	} else if (d->kind == SSC_SCREEN_DOWN) {
		/* The HAL consumes the first two fields. Uke carries a full
		 * 16-word event. Keep the remaining words opaque and private.
		 */
		if (sample.count != 2 && sample.count != 16)
			return -EBADMSG;
		if (sample.count == 2) {
			memset(out + 2, 0, 14 * sizeof(*out));
			out[2] = -1;
		}
	} else if (sample.count != d->dimensions) {
		return -EBADMSG;
	}
	if (!sample.status)
		return -EAGAIN;
	for (i = 0; i < sample.count; i++)
		out[i] = sample.value[i];
	return 0;
}

static int ssc_sample_values(struct ssc_sensor *s, const struct uke_ssc_event *event,
			     s64 value[SSC_SAMPLE_MAX])
{
	const struct ssc_description *d = s->description;
	struct uke_ssc_sample sample;
	struct uke_ssc_proximity proximity;
	unsigned int i;
	int ret;

	if (d->kind >= SSC_SCREEN_DOWN)
		return ssc_algorithm_event(d, event, value);
	if (d->kind >= SSC_STEPS)
		return ssc_feature_event(d->kind, event, value);
	if (s->standard_sar || (d->kind == SSC_SAR && event->message == 1025))
		return ssc_sar_standard(s, event, value);
	if (d->kind == SSC_PROXIMITY || d->kind == SSC_SAR) {
		if (event->message != (s->attributes.stream_type ? 769 : 1031))
			return -ENOMSG;
		ret = uke_ssc_decode_proximity(event->payload, d->kind == SSC_SAR, &proximity);
		if (ret || !proximity.status)
			return ret ? ret : -EAGAIN;
		if (d->kind == SSC_SAR && ssc_sar_physical(s))
			s->controller->sar_ticks = 0;
		value[0] = proximity.near;
		return 0;
	}
	if (event->message != 1025)
		return -ENOMSG;
	/* These identified Uke ALS endpoints also report six fields.
	 * Publish only the first lux field; other channels retain unknown units.
	 */
	if (d->kind == SSC_LIGHT &&
	    ((!strcmp(d->datatype, "ambient_light") &&
	      !strcmp(s->attributes.name, "stk_stk3bcx")) ||
	     (!strcmp(d->datatype, "ambient_light_back") &&
	      !strcmp(s->attributes.name, "sip1328 back ambient")))) {
		ret = uke_ssc_decode_sample(event->payload, 0, &sample);
		if (!ret && sample.count != 2 && sample.count != 6)
			ret = -EBADMSG;
	} else {
		ret = uke_ssc_decode_sample(event->payload, d->dimensions, &sample);
	}
	if (ret || !sample.status)
		return ret ? ret : -EAGAIN;
	/* This API specifies HIGH for valid data and UNRELIABLE while stabilizing. */
	if ((d->kind == SSC_TEMPERATURE || d->kind == SSC_COLOR_TEMPERATURE) &&
	    sample.status != 3)
		return -EAGAIN;
	/*
	 * A well-formed front color zero cannot anchor white balance.
	 * Only exact IEEE zeros qualify. Keep range failures separate.
	 */
	if (d->kind == SSC_COLOR_TEMPERATURE && !(sample.value[0] & 0x7fffffffU)) {
		struct ssc_controller *c = s->controller;

		if (event->ticks > s->last_color_tick && (s->stream_active ||
		    (c->pending && c->pending_sensor == s &&
		     c->pending_command == UKE_SSC_ON_CHANGE)))
			s->color_zero = true;
		return -EAGAIN;
	}
	for (i = 0; i < ssc_sample_channels(d); i++) {
		ret = uke_ssc_fixed(sample.value[i], d->multiplier, &value[i]);
		if (ret || (d->kind == SSC_LIGHT && value[i] < 0))
			return ret ? ret : -ERANGE;
		if (d->kind == SSC_COLOR_TEMPERATURE && (value[i] <= 0 || value[i] > INT_MAX))
			return -ERANGE;
		/* Unit-quaternion components are bounded; do not normalize or fuse. */
		if (d->kind == SSC_QUATERNION &&
		    (value[i] < -1000000 || value[i] > 1000000))
			return -ERANGE;
	}
	return 0;
}

/* Only classify messages for this endpoint. Other indications share the link. */
static bool ssc_report_valid(struct ssc_sensor *s, const struct uke_ssc_event *event,
			     s64 value[SSC_SAMPLE_MAX])
{
	int ret;

	if (!s->ready)
		return false;
	if (s->description->kind == SSC_PROXIMITY ||
	    (s->description->kind == SSC_SAR && !s->standard_sar &&
	     !(event->message == 1025 && ssc_sar_physical(s)))) {
		if (event->message != (s->attributes.stream_type ? 769 : 1031))
			return false;
	} else if (s->description->kind < SSC_STEPS && event->message != 1025) {
		return false;
	}
	if (!event->ticks || (s->ticks && event->ticks <= s->ticks)) {
		s->stats.tick++;
		return false;
	}
	ret = ssc_sample_values(s, event, value);
	/* Trace only the requested motion streams, including data before ACK. */
	if (trace_uke_ssc_motion_enabled() &&
	    (s->description->kind == SSC_GYRO || s->description->kind == SSC_GRAVITY)) {
		struct ssc_controller *c = s->controller;

		if (s->stream_active || (c->pending && c->pending_sensor == s &&
					 c->pending_command == UKE_SSC_STREAM))
			trace_uke_ssc_motion(s->description->kind == SSC_GYRO,
					     c->generation, s->revision, event->ticks,
					     s->sample_sequence, s->stream_active, ret);
	}
	if (ret == -EAGAIN)
		s->stats.quality++;
	else if (ret && ret != -ENOMSG)
		s->stats.malformed++;
	return !ret;
}

static bool ssc_attributes_usable(const struct ssc_description *description,
				 const struct uke_ssc_attributes *attributes)
{
	bool streaming = description->dimensions >= 3 || description->kind == SSC_TEMPERATURE;
	bool logical_rear = description->kind == SSC_LIGHT &&
		!strcmp(description->datatype, "ambient_light_back") &&
		!strcmp(attributes->name, "sip1328 back ambient");

	if (description->kind >= SSC_SCREEN_DOWN) {
		if (!attributes->available || attributes->hlos_incompatible)
			return false;
		switch (description->kind) {
		case SSC_SCREEN_DOWN:
		case SSC_AMD:
			return attributes->stream_type == 1 &&
			       !strcmp(attributes->name, description->datatype);
		case SSC_MATRIX:
			return !attributes->stream_type && ssc_rate(attributes);
		case SSC_DELTA:
			/* No verified public event schema. Discovery only. */
			return false;
		default:
			return attributes->stream_type == 1;
		}
	}
	if (description->kind >= SSC_STEPS)
		return attributes->available && !attributes->hlos_incompatible &&
		       attributes->stream_type == (description->kind >= SSC_SIGNIFICANT ? 2 : 1);
	if (!strcmp(description->datatype, "sar_algo"))
		return attributes->available && !attributes->hlos_incompatible &&
		       attributes->stream_type == 1 && !strcmp(attributes->name, "sar_detector");
	if (description->kind == SSC_FLICKER)
		return attributes->available && !attributes->hlos_incompatible &&
		       attributes->stream_type == 1 &&
		       !strcmp(attributes->name, "sip1328 flicker stream");

	/* The available OEM rear ALS explicitly advertises physical=false. */
	return attributes->available &&
	       (attributes->physical || logical_rear || description->kind == SSC_GRAVITY ||
		description->kind == SSC_QUATERNION) &&
	       !attributes->hlos_incompatible &&
	       attributes->stream_type <= 1 && (attributes->stream_type || ssc_rate(attributes)) &&
	       (!streaming || !attributes->stream_type) &&
	       (description->kind != SSC_COLOR_TEMPERATURE || attributes->stream_type == 1);
}

static int ssc_sensor_attributes(struct ssc_sensor *s, struct uke_ssc_view wire,
				 struct uke_ssc_attributes *out)
{
	const struct ssc_description *d = s->description;
	int ret;

	s->standard_sar = false;
	ret = uke_ssc_decode_attributes(wire, d->datatype, d->api, out);
	if (ret == -ENOMSG && (d->kind == SSC_SCREEN_DOWN || d->kind == SSC_EQM))
		return uke_ssc_decode_attributes(wire, d->datatype, "sns_std_sensor.proto", out);
	if (ret != -ENOMSG || d->kind != SSC_SAR || strcmp(d->datatype, "sar_algo"))
		return ret;

	ret = uke_ssc_decode_attributes(wire, d->datatype, "sns_std_sensor.proto", out);
	if (!ret && ssc_attributes_usable(d, out))
		s->standard_sar = true;
	return ret;
}

/* Preserve the raw IEEE-754 words without assigning channel units. */
static ssize_t ssc_sar_read_frame(struct device *dev, char *buf, bool algo)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;
	unsigned int words = algo ? ARRAY_SIZE(c->sar_algo_frame) : ARRAY_SIZE(c->sar_frame);
	u32 frame[UKE_SSC_VALUES_MAX];
	u64 ticks = 0, sequence = 0;
	unsigned int i;
	ssize_t n;

	spin_lock_irqsave(&c->state, flags);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		if (!s->ready || !ssc_current(c) || s->need_stop ||
		    !s->stream_active || s->error || !(s->stream_users & SSC_STREAM_FEATURE) ||
		    !s->ticks)
			continue;
		if (algo) {
			if (!s->standard_sar || s->ticks != c->sar_algo_ticks)
				continue;
			memcpy(frame, c->sar_algo_frame, sizeof(c->sar_algo_frame));
		} else {
			if (!ssc_sar_physical(s) || s->ticks != c->sar_ticks)
				continue;
			memcpy(frame, c->sar_frame, sizeof(c->sar_frame));
		}
		ticks = s->ticks;
		sequence = s->sample_sequence;
		break;
	}
	spin_unlock_irqrestore(&c->state, flags);
	if (!ticks)
		return -ENODATA;

	n = sysfs_emit(buf, "1 %llu %llu", sequence, ticks);
	for (i = 0; i < words; i++)
		n += sysfs_emit_at(buf, n, " %08x", frame[i]);
	return n + sysfs_emit_at(buf, n, "\n");
}

static ssize_t ssc_sar_frame_show(struct device *dev, struct device_attribute *attr,
				  char *buf)
{
	return ssc_sar_read_frame(dev, buf, false);
}

static ssize_t ssc_sar_algo_frame_show(struct device *dev, struct device_attribute *attr,
				       char *buf)
{
	return ssc_sar_read_frame(dev, buf, true);
}

static int ssc_read_scale(const struct ssc_description *description, int *val, int *val2)
{
	if (description->multiplier == 1)
		return -EINVAL;
	if (description->kind == SSC_TEMPERATURE) {
		*val = 1; *val2 = 0;
		return IIO_VAL_INT;
	}
	*val = 0; *val2 = 1;
	return IIO_VAL_INT_PLUS_MICRO;
}

/* The caller holds c->state, including the waveform scan buffer. */
static void ssc_publish_flicker_wave(struct ssc_sensor *s,
				     const struct uke_ssc_event *event)
{
	union ssc_flicker_wave_scan *scan = s->wave_scan;
	bool iio_wave = s->waveform_buffer && !s->buffer_fault;
	struct uke_ssc_flicker_wave wave;
	unsigned int i;
	s64 sample;

	if ((!iio_wave && !s->camera_flicker) || !s->registered || !s->ready ||
	    !s->stream_active || event->ticks <= s->wave_ticks ||
	    uke_ssc_decode_flicker_wave(event->payload, &wave))
		return;

	memset(scan, 0, sizeof(*scan));
	for (i = 0; i < wave.count; i++) {
		if (uke_ssc_fixed(wave.sample[i], SSC_FLICKER_WAVE_SCALE, &sample) ||
		    sample < S32_MIN || sample > S32_MAX)
			return;
		scan->fields.values[i] = sample;
	}
	scan->fields.count = wave.count;
	scan->fields.hardware = wave.flicker_hw;
	scan->fields.clear_buffer = wave.clear_buffer;
	scan->fields.status = wave.status;
	scan->fields.ticks = event->ticks;
	s->wave_ticks = event->ticks;
	if (s->camera_flicker) {
		scan->fields.camera_arrival = ktime_get_boottime_ns();
		s->camera_flicker->publish(s->camera_flicker, scan->storage);
		/* Keep an IIO scan without the timestamp element zero-filled. */
		scan->fields.camera_arrival = 0;
	}
	if (iio_wave && iio_push_to_buffers_with_ts(s->iio, scan->storage, sizeof(scan->storage),
						     iio_get_time_ns(s->iio)))
		s->stats.raw_drops++;
}

/* c->state protects metadata. The IIO configuration is claimed or active.
 * Other SSC clients can raise the physical rate above the requested rate.
 * Reserve one extra sample and budget against every advertised gyro rate.
 */
static int ssc_batch_check(struct ssc_sensor *s, u32 period)
{
	const struct uke_ssc_attributes *a = &s->attributes;
	unsigned int i, slots;

	if (!period)
		return 0;
	if (s->description->kind != SSC_GYRO || !s->ready || !a->physical ||
	    a->stream_type || !a->fifo_depth || !a->rate_count ||
	    !s->timestamp_at_acquisition || !s->iio->buffer->batch_reads)
		return -EOPNOTSUPP;
	if (period > UKE_SSC_BATCH_MAX_US || s->iio->buffer->watermark < 2)
		return -ERANGE;
	slots = min_t(unsigned int, UKE_SSC_EVENTS_MAX, a->fifo_depth);
	slots = min_t(unsigned int, slots, s->iio->buffer->length);
	if (slots < 2)
		return -ERANGE;
	for (i = 0; i < a->rate_count; i++) {
		s64 rate;

		if (uke_ssc_fixed(a->rate[i], 1000000, &rate) || rate <= 0 ||
		    rate > div_u64((slots - 1) * 1000000000000ULL, period))
			return -ERANGE;
	}
	return 0;
}

static void ssc_gyro_observe(struct ssc_gyro_delivery *d, const struct uke_ssc_events *events)
{
	unsigned int i, samples = 0;

	for (i = 0; i < events->count; i++) {
		const struct uke_ssc_event *event = &events->event[i];

		if (event->message == 1025)
			samples++;
		if (event->message == 768 &&
		    uke_ssc_decode_config(event->payload, &d->config)) {
			d->config = (struct uke_ssc_config){};
			d->bad_config++;
		}
	}
	if (!samples)
		return;
	d->reports++;
	d->samples += samples;
	d->multi += samples > 1;
	if (samples > d->peak)
		d->peak = samples;
}

static void ssc_report(struct qmi_handle *qmi, struct sockaddr_qrtr *peer,
		       struct qmi_txn *txn, const void *decoded)
{
	struct ssc_controller *c = container_of(qmi, struct ssc_controller, client);
	const struct ssc_qmi_report *report = decoded;
	struct uke_ssc_view wire = { report->payload, report->length };
	const struct uke_ssc_suid lookup = { 0xababababababababULL, 0xababababababababULL };
	struct uke_ssc_events *events;
	struct uke_ssc_suids suids;
	struct uke_ssc_attributes attributes;
	unsigned long flags;
	unsigned int i, j;
	bool is_lookup;
	int ret;

	if (!report->client_valid || !report->payload_valid || !report->length ||
	    report->length > UKE_SSC_MESSAGE_MAX)
		return;
	events = kmalloc(sizeof(*events), GFP_KERNEL);
	if (!events)
		return;
	spin_lock_irqsave(&c->state, flags);
	if (!ssc_current(c) || !c->client_known || report->client != c->client_id ||
	    peer->sq_node != c->peer.sq_node || peer->sq_port != c->peer.sq_port)
		goto out;
	is_lookup = !uke_ssc_decode_events(wire, lookup, events);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		if (!s->declared)
			continue;
		if (!is_lookup && (!s->have_suid || uke_ssc_decode_events(wire, s->suid, events)))
			continue;
		if (!is_lookup && s->description->kind == SSC_GYRO && s->ready &&
		    (s->stream_active || (c->pending && c->pending_sensor == s &&
					  c->pending_command == UKE_SSC_STREAM)))
			ssc_gyro_observe(&c->gyro, events);
		for (j = 0; j < events->count; j++) {
			const struct uke_ssc_event *event = &events->event[j];
			s64 scan[SSC_SCAN_MAX] = {};

			if (is_lookup) {
				bool pair;

				if (event->message != 768)
					continue;
				ret = uke_ssc_decode_suids(event->payload, s->description->datatype, &suids);
				if (ret)
					continue;
				pair = s->description->kind == SSC_AMD && suids.count == 2;
				if (s->have_suid && s->amd_pair &&
				    ssc_same_pair(s->suid, s->amd_other, &suids))
					continue;
				if (s->have_suid && (s->amd_pair || suids.count != 1 ||
						     !ssc_uid_equal(s->suid, suids.suid[0]))) {
					/* Closing the socket also releases requests to the old SUID. */
					ssc_invalidate_locked(c);
					ssc_schedule_locked(c);
					goto out;
				}
				if (!pair && suids.count != 1) {
					s->have_suid = s->ready = s->stream_active = false;
					s->revision++;
					s->error = -ENODEV;
					ssc_sample_invalidate_locked(s);
				} else if (!s->have_suid || !ssc_uid_equal(s->suid, suids.suid[0])) {
					s->amd_pair = s->amd_retry = pair;
					if (pair)
						s->amd_other = suids.suid[1];
					s->suid = suids.suid[0];
					s->have_suid = s->need_metadata = true;
					s->ready = s->stream_active = false;
					s->revision++;
					s->error = -EAGAIN;
					ssc_sample_invalidate_locked(s);
					ssc_schedule_locked(c);
				}
				continue;
			}
			/* Metadata replacement or a fault invalidates an earlier sample,
			 * even when a later attributes event makes this sensor ready again.
			 */
			if ((event->message == 128 || event->message == 130) && c->pending_sensor == s)
				ssc_pending_clear(&c->staged);
			if (event->message == 128) {
				if (i == SSC_FRONT_LIGHT || i == SSC_REAR_LIGHT)
					ssc_dual_reset_locked(c, -EAGAIN);
				ret = ssc_sensor_attributes(s, event->payload, &attributes);
				/* Only probe the peer after identifying the CCD provider.
				 * No stream is allowed until the exact name is checked.
				 */
				if (s->amd_retry && !ret && !strcmp(attributes.name, "ccd_amd")) {
					s->amd_retry = false;
					swap(s->suid, s->amd_other);
					s->revision++;
					s->need_metadata = true;
					s->error = -EAGAIN;
					complete_all(&s->metadata_done);
					ssc_schedule_locked(c);
					break;
				}
				s->amd_retry = false;
				s->ready = false;
				s->error = ret ? ret : -ENODEV;
				if (!ret) {
					s64 requested;

					s->attributes = attributes;
					s->rate = ssc_rate(&attributes);
					if (s->requested_gyro_rate) {
						if (uke_ssc_fixed(s->requested_gyro_rate, 1000000, &requested))
							s->requested_gyro_rate = 0;
						else
							s->requested_gyro_rate = uke_ssc_select_rate(&attributes, requested);
					}
					s->ready = ssc_attributes_usable(s->description, &attributes);
					if (s->ready)
						s->error = 0;
				}
				if (!s->ready) {
					s->need_stop |= s->stream_active;
					ssc_sample_invalidate_locked(s);
				}
				s->need_apply = true;
				complete_all(&s->metadata_done);
				ssc_schedule_locked(c);
				continue;
			}
			if (event->message == 130) {
				if (i == SSC_FRONT_LIGHT || i == SSC_REAR_LIGHT) {
					ssc_dual_reset_locked(c, -EREMOTEIO);
					/* A failed front sensor does not own rear-only mode. */
					if ((i == SSC_REAR_LIGHT) ==
					    (c->dual.lid_known && c->dual.lid_closed))
						c->dual.buffer_fault |= c->dual.buffered;
				}
				s->ready = false;
				if (s->stream_active)
					ssc_fault_buffers(s);
				s->need_stop |= s->stream_active;
				s->error = -EREMOTEIO;
				complete_all(&s->metadata_done);
				ssc_sample_invalidate_locked(s);
				ssc_schedule_locked(c);
				continue;
			}
			if (s->description->kind == SSC_FLICKER &&
			    event->message == SSC_FLICKER_WAVE_EVENT) {
				ssc_publish_flicker_wave(s, event);
				continue;
			}
			if (!ssc_report_valid(s, event, scan))
				continue;
			if (!s->stream_active) {
				if (c->pending && c->pending_sensor == s &&
				    (c->pending_command == UKE_SSC_STREAM ||
				     c->pending_command == UKE_SSC_ON_CHANGE))
					ssc_stage_locked(s, scan, event->ticks);
				continue;
			}
			ssc_publish_locked(s, scan, event->ticks);
		}
	}
out:
	spin_unlock_irqrestore(&c->state, flags);
	kfree(events);
}

static void ssc_message(struct qmi_handle *qmi, struct sockaddr_qrtr *peer,
			const void *data, size_t count)
{
	struct uke_ssc_view wire = { data, count };
	struct ssc_qmi_response response = {};
	struct ssc_qmi_report *report;
	struct qmi_txn *txn;
	u16 transaction;
	bool is_response;
	int ret;

	if (count < 7)
		return;
	is_response = wire.data[0] == QMI_RESPONSE;
	if (uke_ssc_qmi_validate(wire, is_response, &transaction))
		return;
	if (is_response) {
		/* Same lifetime/lock order as qmi_handle_message; never retain txn. */
		mutex_lock(&qmi->txn_lock);
		txn = idr_find(&qmi->txns, transaction);
		if (!txn) {
			mutex_unlock(&qmi->txn_lock);
			return;
		}
		mutex_lock(&txn->lock);
		mutex_unlock(&qmi->txn_lock);
		ret = qmi_decode_message(data, count, ssc_response_ei, &response);
		if (ret >= 0 && (size_t)ret == count - 7)
			ssc_response(qmi, peer, txn, &response);
		mutex_unlock(&txn->lock);
	} else {
		report = kzalloc(sizeof(*report), GFP_KERNEL);
		if (!report)
			return;
		ret = qmi_decode_message(data, count, ssc_report_ei, report);
		if (ret >= 0 && (size_t)ret == count - 7)
			ssc_report(qmi, peer, NULL, report);
		kfree(report);
	}
}

static const struct qmi_ops ssc_client_ops = {
	.net_reset = ssc_client_reset, .msg_handler = ssc_message,
};
static const struct qmi_ops ssc_lookup_ops = { .new_server = ssc_new_server, .del_server = ssc_del_server };

static void ssc_close_client(struct ssc_controller *c);

static int ssc_start(struct ssc_sensor *s)
{
	struct ssc_controller *c = s->controller;
	struct uke_ssc_suid uid;
	u32 rate, period = 0;
	unsigned long flags;
	bool on_change;
	int ret;

	spin_lock_irqsave(&c->state, flags);
	if (!ssc_current(c) || !s->ready) {
		spin_unlock_irqrestore(&c->state, flags);
		return -ENODEV;
	}
	uid = s->suid;
	on_change = s->attributes.stream_type != 0;
	rate = on_change ? 0 : ssc_configured_rate(s);
	if (s->description->kind == SSC_GYRO) {
		if (s->buffered) {
			period = s->batch_us;
			ret = ssc_batch_check(s, period);
			if (ret) {
				s->buffer_fault = true;
				s->need_stop |= s->stream_active;
				if (s->need_stop)
					ssc_schedule_locked(c);
				spin_unlock_irqrestore(&c->state, flags);
				return ret;
			}
		}
		c->gyro = (struct ssc_gyro_delivery){};
		s->active_gyro_rate = rate;
	}
	s->ticks = s->wave_ticks = 0;
	s->stream_active = false;
	s->color_zero = false;
	if (s == &c->sensor[SSC_FRONT_LIGHT] || s == &c->sensor[SSC_REAR_LIGHT]) {
		ssc_dual_reset_locked(c, -EAGAIN);
		if (c->dual.iio && (c->dual.direct || c->dual.buffered))
			ssc_schedule_locked(c);
	}
	s->error = 0;
	ssc_sample_invalidate_locked(s);
	spin_unlock_irqrestore(&c->state, flags);
	ret = ssc_request(c, s, on_change ? UKE_SSC_ON_CHANGE : UKE_SSC_STREAM,
			  uid, NULL, rate, period);
	if (ret) {
		/* A lost acknowledgement leaves stream ownership uncertain. */
		spin_lock_irqsave(&c->state, flags);
		ssc_fault_buffers(s);
		ssc_invalidate_locked(c);
		ssc_schedule_locked(c);
		spin_unlock_irqrestore(&c->state, flags);
		ssc_close_client(c);
	}
	return ret;
}

/* A report may arrive while the direct reader retakes the control lock. */
static bool ssc_color_retry_locked(struct ssc_sensor *s, u64 epoch)
{
	lockdep_assert_held(&s->controller->state);
	return s->description->kind == SSC_COLOR_TEMPERATURE &&
	       s->attributes.stream_type == 1 && s->sample_epoch == epoch &&
	       s->ready && s->stream_active && !s->need_stop && !s->error &&
	       s->stream_users == SSC_STREAM_DIRECT && !s->ticks &&
	       s->color_zero && !s->color_retried;
}

static int ssc_stop_request(struct ssc_sensor *s, const u64 *retry_epoch)
{
	struct ssc_controller *c = s->controller;
	struct uke_ssc_suid uid;
	unsigned long flags;
	bool active;
	int ret = 0;

	spin_lock_irqsave(&c->state, flags);
	active = ssc_current(c) && s->have_suid && s->stream_active;
	if (retry_epoch) {
		if (!active || !ssc_color_retry_locked(s, *retry_epoch)) {
			spin_unlock_irqrestore(&c->state, flags);
			return 1;
		}
		s->color_retried = true;
	}
	uid = s->suid;
	s->stream_active = false;
	s->need_stop = false;
	s->ticks = s->wave_ticks = 0;
	ssc_sample_invalidate_locked(s);
	if (s == &c->sensor[SSC_FRONT_LIGHT] || s == &c->sensor[SSC_REAR_LIGHT]) {
		ssc_dual_reset_locked(c, -EAGAIN);
		if (c->dual.iio && (c->dual.direct || c->dual.buffered))
			ssc_schedule_locked(c);
	}
	spin_unlock_irqrestore(&c->state, flags);
	if (active)
		ret = ssc_request(c, s, UKE_SSC_DISABLE, uid, NULL, 0, 0);
	if (ret) {
		/* A refused stop closes the socket rather than retaining an unknown request. */
		spin_lock_irqsave(&c->state, flags);
		ssc_invalidate_locked(c);
		ssc_schedule_locked(c);
		spin_unlock_irqrestore(&c->state, flags);
		ssc_close_client(c);
	}
	return ret;
}

static int ssc_stop(struct ssc_sensor *s)
{
	return ssc_stop_request(s, NULL);
}

/* Restore persistent demand across namespace changes. A direct reader drops
 * its own bit when its sample epoch ends; it never restarts after a reset.
 */
static unsigned int ssc_stream_wanted(const struct ssc_sensor *s)
{
	unsigned int wanted = SSC_STREAM_DUAL | SSC_STREAM_FLICKER_CAMERA | SSC_STREAM_FEATURE;

	if (!s->buffer_fault)
		wanted |= SSC_STREAM_BUFFER;
	if (!s->heading_fault)
		wanted |= SSC_STREAM_HEADING_BUFFER;
	return s->stream_users & wanted;
}

static bool ssc_stream_user_valid(unsigned int user)
{
	return user == SSC_STREAM_FEATURE || user == SSC_STREAM_DIRECT || user == SSC_STREAM_BUFFER ||
	       user == SSC_STREAM_DUAL || user == SSC_STREAM_HEADING_DIRECT ||
	       user == SSC_STREAM_HEADING_BUFFER || user == SSC_STREAM_FLICKER_CAMERA;
}

static int ssc_stream_get(struct ssc_sensor *s, unsigned int user)
{
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	bool active;
	int ret;

	lockdep_assert_held(&c->control);
	if (!ssc_stream_user_valid(user))
		return -EINVAL;
	spin_lock_irqsave(&c->state, flags);
	if (s->description->kind == SSC_ACCEL)
		c->accel_batch.next_axis = 0;
	if (s->stream_users & user) {
		spin_unlock_irqrestore(&c->state, flags);
		return -EBUSY;
	}
	if (!ssc_current(c) || !s->ready || s->need_stop) {
		spin_unlock_irqrestore(&c->state, flags);
		return -ENODEV;
	}
	active = s->stream_active;
	s->stream_users |= user;
	spin_unlock_irqrestore(&c->state, flags);
	/* Never replace a live request belonging to a different consumer. */
	ret = active ? 0 : ssc_start(s);
	if (ret) {
		spin_lock_irqsave(&c->state, flags);
		s->stream_users &= ~user;
		spin_unlock_irqrestore(&c->state, flags);
	}
	return ret;
}

static int ssc_stream_put(struct ssc_sensor *s, unsigned int user)
{
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	unsigned int remaining;

	lockdep_assert_held(&c->control);
	if (!ssc_stream_user_valid(user))
		return -EINVAL;
	spin_lock_irqsave(&c->state, flags);
	if (!(s->stream_users & user)) {
		spin_unlock_irqrestore(&c->state, flags);
		return -EINVAL;
	}
	s->stream_users &= ~user;
	/* A faulted buffer keeps its ownership bit until disable, but cannot
	 * keep another client's subscription alive. Direct reads still count.
	 */
	remaining = ssc_stream_wanted(s) |
		(s->stream_users & (SSC_STREAM_DIRECT | SSC_STREAM_HEADING_DIRECT));
	spin_unlock_irqrestore(&c->state, flags);
	/* Only the final owner disables the shared SSC request. Fault/restart
	 * recovery still uses ssc_stop()/client release independently of demand.
	 */
	return remaining ? 0 : ssc_stop(s);
}

/* Keep the original feature list and scalar ABI stable for older clients. */
static ssize_t ssc_algorithms_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;
	unsigned int i;
	ssize_t n = 0;

	spin_lock_irqsave(&c->state, flags);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];
		bool ready = ssc_current(c) && s->ready && !s->need_stop;

		if (s->description->kind < SSC_SCREEN_DOWN)
			continue;
		n += sysfs_emit_at(buf, n, "%s %u %u %u %u %d %llu\n",
				   s->description->datatype, ready,
				   !!(s->stream_users & SSC_STREAM_FEATURE),
				   ready && s->stream_active, s->have_suid, s->error,
				   s->stats.malformed);
	}
	spin_unlock_irqrestore(&c->state, flags);
	return n;
}

static ssize_t ssc_algorithm_samples_show(struct device *dev,
					  struct device_attribute *attr, char *buf)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;
	unsigned int i, j;
	ssize_t n = 0;

	spin_lock_irqsave(&c->state, flags);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		if (s->description->kind < SSC_SCREEN_DOWN || !ssc_current(c) ||
		    !s->ready || !s->stream_active || s->need_stop || s->error ||
		    !s->ticks || !(s->stream_users & SSC_STREAM_FEATURE))
			continue;
		if (attr == &dev_attr_ssc_screen_down_frame &&
		    (s->description->kind != SSC_SCREEN_DOWN || s->sample[2] < 0))
			continue;
		if (attr == &dev_attr_ssc_gyro_rotation_frame &&
		    (s->description->kind != SSC_MATRIX || s->sample[9] < 0))
			continue;
		n += sysfs_emit_at(buf, n, "%s %llu %llu", s->description->datatype,
				   s->sample_sequence, s->ticks);
		for (j = 0; j < (attr == &dev_attr_ssc_algorithm_samples ?
				 s->description->dimensions : ssc_sample_channels(s->description)); j++)
			n += sysfs_emit_at(buf, n, " %08x", (u32)s->sample[j]);
		n += sysfs_emit_at(buf, n, "\n");
	}
	spin_unlock_irqrestore(&c->state, flags);
	return n;
}

static bool ssc_feature(const struct ssc_sensor *s)
{
	return s->description->kind == SSC_SAR ||
	       (s->description->kind >= SSC_STEPS && s->description->kind < SSC_SCREEN_DOWN);
}

static ssize_t ssc_features_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;
	unsigned int i;
	ssize_t n = 0;

	spin_lock_irqsave(&c->state, flags);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];
		bool ready = ssc_current(c) && s->ready && !s->need_stop;

		if (ssc_feature(s))
			n += sysfs_emit_at(buf, n, "%s %u %u %u\n", s->description->datatype,
					   ready, !!(s->stream_users & SSC_STREAM_FEATURE),
					   ready && s->stream_active);
	}
	spin_unlock_irqrestore(&c->state, flags);
	return n;
}

static ssize_t ssc_feature_samples_show(struct device *dev, struct device_attribute *attr,
				       char *buf)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;
	unsigned int i;
	ssize_t n = 0;

	spin_lock_irqsave(&c->state, flags);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		if (!ssc_feature(s) || !ssc_current(c) || !s->ready || s->need_stop ||
		    s->error || !s->ticks || !(s->stream_users & SSC_STREAM_FEATURE) ||
		    (!s->stream_active && s->description->kind < SSC_SIGNIFICANT))
			continue;
		n += sysfs_emit_at(buf, n, "%s %llu %llu %lld\n", s->description->datatype,
				   s->sample_sequence, s->ticks, s->sample[0]);
	}
	spin_unlock_irqrestore(&c->state, flags);
	return n;
}

static ssize_t ssc_features_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	size_t len = count;
	unsigned long flags;
	unsigned int i;
	bool enable;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (len && buf[len - 1] == '\n')
		len--;
	if (len < 3 || buf[len - 2] != ' ' || (buf[len - 1] != '0' && buf[len - 1] != '1'))
		return -EINVAL;
	enable = buf[len - 1] == '1';
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];
		const char *name = s->description->datatype;
		bool held;
		int ret = 0;

		if ((attr == &dev_attr_ssc_algorithms ? s->description->kind < SSC_SCREEN_DOWN :
		     !ssc_feature(s)) || strlen(name) != len - 2 || memcmp(buf, name, len - 2))
			continue;
		mutex_lock(&c->control);
		spin_lock_irqsave(&c->state, flags);
		held = s->stream_users & SSC_STREAM_FEATURE;
		spin_unlock_irqrestore(&c->state, flags);
		if (enable != held)
			ret = enable ? ssc_stream_get(s, SSC_STREAM_FEATURE) :
				       ssc_stream_put(s, SSC_STREAM_FEATURE);
		mutex_unlock(&c->control);
		if (ret)
			return ret;
		return count;
	}
	return -EINVAL;
}

struct ssc_sample_identity {
	u64 generation, revision, sequence;
};

static int ssc_sample_status_locked(struct ssc_sensor *s, u64 epoch)
{
	struct ssc_controller *c = s->controller;

	lockdep_assert_held(&c->state);
	if (!ssc_current(c) || s->sample_epoch != epoch)
		return s->error ? s->error : -ENOTCONN;
	if (!s->ready || !s->stream_active || s->need_stop || s->error)
		return s->error ? s->error : -ENODATA;
	return s->ticks ? 0 : -EINPROGRESS;
}

static bool ssc_sample_wait_done(struct ssc_sensor *s, u64 epoch)
{
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	bool done;

	spin_lock_irqsave(&c->state, flags);
	done = ssc_sample_status_locked(s, epoch) != -EINPROGRESS;
	spin_unlock_irqrestore(&c->state, flags);
	return done;
}

/* The caller keeps the IIO direct-mode claim and its stream user bit.
 * Only the first-sample wait may run outside the QMI transaction lock.
 */
static int ssc_wait_sample(struct ssc_sensor *s, s64 sample[SSC_SAMPLE_MAX],
			   struct ssc_sample_identity *identity)
{
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	unsigned long deadline = jiffies + SSC_TIMEOUT;
	bool color = s->description->kind == SSC_COLOR_TEMPERATURE;
	bool check_color = color;
	bool saw_color_zero = false;
	u64 epoch;
	int ret;

	lockdep_assert_held(&c->control);
	spin_lock_irqsave(&c->state, flags);
	epoch = s->sample_epoch;
	while ((ret = ssc_sample_status_locked(s, epoch)) == -EINPROGRESS) {
		unsigned long now = jiffies, left = deadline - now;

		if (time_after_eq(now, deadline)) {
			ret = color && (s->color_zero || saw_color_zero) ? -ENODATA : -ETIMEDOUT;
			break;
		}
		spin_unlock_irqrestore(&c->state, flags);
		mutex_unlock(&c->control);
		wait_event_timeout(s->sample_wait, ssc_sample_wait_done(s, epoch),
				   check_color ? min(left, SSC_COLOR_ZERO_GRACE) : left);
		mutex_lock(&c->control);
		spin_lock_irqsave(&c->state, flags);
		if (!check_color)
			continue;
		check_color = false;
		if (ssc_sample_status_locked(s, epoch) != -EINPROGRESS)
			continue;
		/* A decoded zero is no usable optical data. Reopen once per
		 * run of zeros and give that subscription its own short grace.
		 */
		if (saw_color_zero ||
		    (s->color_zero && !ssc_color_retry_locked(s, epoch))) {
			ret = -ENODATA;
			break;
		}
		if (!s->color_zero || time_after_eq(jiffies, deadline))
			continue;
		saw_color_zero = true;
		spin_unlock_irqrestore(&c->state, flags);
		ret = ssc_stop_request(s, &epoch);
		if (ret < 0)
			return ret;
		spin_lock_irqsave(&c->state, flags);
		if (ret)
			continue;
		if (!ssc_current(c) || !s->ready || s->sample_epoch != epoch + 1 ||
		    time_after_eq(jiffies, deadline)) {
			ret = time_after_eq(jiffies, deadline) ? -ETIMEDOUT : -ENOTCONN;
			break;
		}
		spin_unlock_irqrestore(&c->state, flags);
		ret = ssc_start(s);
		if (ret)
			return ret;
		spin_lock_irqsave(&c->state, flags);
		epoch += 2;
		check_color = true;
	}
	if (!ret) {
		memcpy(sample, s->sample, sizeof(s->sample));
		if (identity)
			*identity = (struct ssc_sample_identity) {
				.generation = c->generation, .revision = s->revision,
				.sequence = s->sample_sequence,
			};
	}
	spin_unlock_irqrestore(&c->state, flags);
	return ret;
}

#include "uke-ssc-proximity-input.h"
#include "uke-ssc-heading-input.h"

static bool ssc_accel_batch_available(struct ssc_sensor *s)
{
	return ssc_current(s->controller) && s->ready && !s->error &&
	       !s->need_stop && !s->stream_active && !s->stream_users;
}

static bool ssc_accel_batch_take(struct ssc_sensor *s, unsigned int axis, s64 *value)
{
	struct ssc_controller *c = s->controller;
	struct ssc_accel_batch *batch = &c->accel_batch;
	u64 now = ktime_get_boottime_ns();

	if (!axis || axis != batch->next_axis || !ssc_accel_batch_available(s) ||
	    batch->reader != task_pid_nr(current) ||
	    batch->reader_start != current->start_boottime ||
	    batch->generation != c->generation || batch->revision != s->revision ||
	    batch->sequence != s->sample_sequence || now < batch->stopped_ns ||
	    now - batch->stopped_ns > SSC_ACCEL_BATCH_NS)
		return false;

	*value = axis == 1 ? batch->y : batch->z;
	batch->next_axis = axis == 1 ? 2 : 0;
	return true;
}

static int ssc_read_sample(struct iio_dev *iio, s64 value[SSC_SAMPLE_MAX],
			   unsigned int axis)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	struct ssc_controller *c = s->controller;
	bool accel = s->description->kind == SSC_ACCEL && axis < 3;
	struct ssc_sample_identity identity = {};
	unsigned long flags;
	bool cached;
	int ret, stop_ret;

	if (!iio_device_claim_direct(iio))
		return -EBUSY;
	mutex_lock(&c->control);
	/* The standard poller reads X, Y and Z in order on one thread. */
	if (accel) {
		spin_lock_irqsave(&c->state, flags);
		cached = ssc_accel_batch_take(s, axis, &value[axis]);
		spin_unlock_irqrestore(&c->state, flags);
		if (cached) {
			ret = 0;
			goto unlock;
		}
	}
	ret = ssc_stream_get(s, SSC_STREAM_DIRECT);
	if (!ret) {
		ret = ssc_wait_sample(s, value, &identity);
		stop_ret = ssc_stream_put(s, SSC_STREAM_DIRECT);
		if (!ret)
			ret = stop_ret;
	}
	spin_lock_irqsave(&c->state, flags);
	if (!ret && (!ssc_current(c) || !s->ready))
		ret = -ENOTCONN;
	if (!ret && accel && !axis && ssc_accel_batch_available(s) &&
	    identity.generation == c->generation && identity.revision == s->revision &&
	    identity.sequence == s->sample_sequence) {
		c->accel_batch = (struct ssc_accel_batch) {
			.generation = identity.generation, .revision = identity.revision,
			.sequence = identity.sequence, .reader_start = current->start_boottime,
			.stopped_ns = ktime_get_boottime_ns(),
			.y = value[1], .z = value[2], .reader = task_pid_nr(current),
			.next_axis = 1,
		};
	}
	spin_unlock_irqrestore(&c->state, flags);
unlock:
	mutex_unlock(&c->control);
	iio_device_release_direct(iio);
	return ret;
}

static int ssc_read_gyro_rate(struct ssc_sensor *s, int *val, int *val2)
{
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	s64 microhertz;
	u32 rate;
	u32 fractional;

	spin_lock_irqsave(&c->state, flags);
	rate = 0;
	if (ssc_current(c) && s->ready && !s->attributes.stream_type)
		rate = s->stream_active ? s->active_gyro_rate : ssc_configured_rate(s);
	spin_unlock_irqrestore(&c->state, flags);
	if (!rate)
		return -ENODEV;
	if (uke_ssc_fixed(rate, 1000000, &microhertz) ||
	    microhertz <= 0 || microhertz > (s64)INT_MAX * 1000000)
		return -ERANGE;
	*val = div_u64_rem(microhertz, 1000000, &fractional);
	*val2 = fractional;
	return IIO_VAL_INT_PLUS_MICRO;
}

static int ssc_write_gyro_rate(struct iio_dev *iio, const struct iio_chan_spec *channel,
			      int val, int val2, long mask)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	u32 selected;
	int ret;

	if (mask != IIO_CHAN_INFO_SAMP_FREQ || val < 0 || val2 < 0 || val2 >= 1000000)
		return -EINVAL;
	if (!iio_device_claim_direct(iio))
		return -EBUSY;
	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	if (!ssc_current(c) || !s->ready) {
		ret = -ENODEV;
	} else if (s->attributes.stream_type) {
		ret = -EOPNOTSUPP;
	} else if (s->stream_active || s->stream_users || s->need_stop) {
		ret = -EBUSY;
	} else {
		selected = uke_ssc_select_rate(&s->attributes, (s64)val * 1000000 + val2);
		ret = selected ? 0 : -EINVAL;
		if (selected)
			s->requested_gyro_rate = selected;
	}
	spin_unlock_irqrestore(&c->state, flags);
	mutex_unlock(&c->control);
	iio_device_release_direct(iio);
	return ret;
}

static int ssc_read_raw(struct iio_dev *iio, const struct iio_chan_spec *channel,
			int *val, int *val2, long mask)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	s64 sample[SSC_SAMPLE_MAX];
	int ret;

	if (mask == IIO_CHAN_INFO_SAMP_FREQ && s->description->kind == SSC_GYRO)
		return ssc_read_gyro_rate(s, val, val2);

	if (mask == IIO_CHAN_INFO_SCALE && s->description->kind == SSC_FLICKER &&
	    channel->scan_index == SSC_FLICKER_WAVE_SCAN_INDEX) {
		*val = 0;
		*val2 = 1000000 / SSC_FLICKER_WAVE_SCALE;
		return IIO_VAL_INT_PLUS_MICRO;
	}
	if (mask == IIO_CHAN_INFO_SCALE)
		return ssc_read_scale(s->description, val, val2);
	if (mask != IIO_CHAN_INFO_RAW || s->description->kind == SSC_QUATERNION ||
	    channel->address >= ssc_sample_channels(s->description))
		return -EINVAL;
	ret = ssc_read_sample(iio, sample, channel->address);
	if (ret)
		return ret;
	if (s->description->kind == SSC_COLOR_TEMPERATURE) {
		*val = sample[0];
		return IIO_VAL_INT;
	}
	iio_val_s64_decompose(sample[channel->address], val, val2);
	return IIO_VAL_INT_64;
}

static int ssc_read_raw_multi(struct iio_dev *iio,
			      const struct iio_chan_spec *channel, int max_len,
			      int *vals, int *val_len, long mask)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	s64 sample[SSC_SAMPLE_MAX];
	unsigned int i;
	int ret;

	if (max_len < 2)
		return -EINVAL;
	if (s->description->kind != SSC_QUATERNION || mask != IIO_CHAN_INFO_RAW) {
		*val_len = 2;
		return ssc_read_raw(iio, channel, &vals[0], &vals[1], mask);
	}
	if (max_len < 4 || !channel->modified ||
	    channel->channel2 != IIO_MOD_QUATERNION || channel->address)
		return -EINVAL;
	/* All four values come from one locked sample and one shared owner. */
	ret = ssc_read_sample(iio, sample, SSC_SAMPLE_MAX);
	if (ret)
		return ret;
	for (i = 0; i < 4; i++)
		if (sample[i] < -1000000 || sample[i] > 1000000)
			return -ERANGE;
	for (i = 0; i < 4; i++)
		vals[i] = sample[i];
	*val_len = 4;
	return IIO_VAL_INT_MULTIPLE;
}

static int ssc_buffer_enable(struct iio_dev *iio)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	u64 sequence;
	bool waveform = s->description->kind == SSC_FLICKER &&
			test_bit(SSC_FLICKER_WAVE_SCAN_INDEX, iio->active_scan_mask);
	int ret;

	if (waveform && iio->scan_bytes != sizeof(*s->wave_scan))
		return -EINVAL;
	if (s->timestamp_at_acquisition && iio_device_get_clock(iio) != CLOCK_BOOTTIME)
		return -EINVAL;

	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	if (s->buffered) {
		spin_unlock_irqrestore(&c->state, flags);
		mutex_unlock(&c->control);
		return -EBUSY;
	}
	if (s->batch_us && (s->stream_active || s->stream_users)) {
		spin_unlock_irqrestore(&c->state, flags);
		mutex_unlock(&c->control);
		return -EBUSY;
	}
	sequence = s->sample_sequence;
	s->buffered = true;
	s->waveform_buffer = waveform;
	if (!s->camera_flicker)
		s->wave_ticks = 0;
	s->buffer_fault = false;
	s->last_acquisition_ns = 0;
	s->use_arrival_time = false;
	spin_unlock_irqrestore(&c->state, flags);
	ret = ssc_stream_get(s, SSC_STREAM_BUFFER);
	if (ret) {
		spin_lock_irqsave(&c->state, flags);
		s->buffered = false;
		s->waveform_buffer = false;
		spin_unlock_irqrestore(&c->state, flags);
	} else {
		spin_lock_irqsave(&c->state, flags);
		/* Only an on-change subscription can replay its current state.
		 * Streaming consumers wait for a new report instead of receiving an
		 * old cached value stamped with the new subscription time. An enable
		 * ACK that already published must not duplicate its first report.
		 */
		if (!s->buffer_fault && !s->waveform_buffer && !s->timestamp_at_acquisition &&
		    s->attributes.stream_type == 1 && ssc_current(c) &&
		    s->ready && s->stream_active && !s->error &&
		    s->ticks && s->registered && s->sample_sequence == sequence) {
			s64 scan[SSC_SCAN_MAX] = {};

			memcpy(scan, s->sample, sizeof(s->sample));
			if (iio_push_to_buffers_with_ts(iio, scan, sizeof(scan), iio_get_time_ns(iio)))
				s->stats.raw_drops++;
		}
		spin_unlock_irqrestore(&c->state, flags);
	}
	mutex_unlock(&c->control);
	return ret;
}

static int ssc_buffer_disable(struct iio_dev *iio)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	struct ssc_controller *c = s->controller;
	unsigned long flags;

	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	s->buffered = false;
	s->waveform_buffer = false;
	WRITE_ONCE(s->batch_us, 0);
	spin_unlock_irqrestore(&c->state, flags);
	ssc_stream_put(s, SSC_STREAM_BUFFER);
	mutex_unlock(&c->control);
	return 0;
}

/* Capability, not physical acceptance. The IIO core creates these attributes
 * atomically with the raw device, before its add event; input may arrive later.
 */
static ssize_t ssc_proximity_input_abi_show(struct device *dev,
					 struct device_attribute *attr, char *buf)
{
	const struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));

	if (s->declared && s->description->kind == SSC_PROXIMITY)
		return sysfs_emit(buf, "1\n");
	return sysfs_emit(buf, "0\n");
}
static DEVICE_ATTR_RO(ssc_proximity_input_abi);
/* Lifetime counters for one raw sensor and its optional derived heading.
 * Snapshot only. No sensor values, SUIDs or firmware requests.
 */
static ssize_t ssc_stream_stats_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	const struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));
	struct ssc_controller *c = s->controller;
	struct ssc_stream_stats stats;
	unsigned long flags;
	unsigned int users;
	u64 generation, revision, published;
	bool active, ready, physical, raw_fault, heading_fault;

	spin_lock_irqsave(&c->state, flags);
	stats = s->stats;
	generation = c->generation;
	revision = s->revision;
	published = s->sample_sequence;
	users = s->stream_users;
	ready = ssc_current(c) && s->ready;
	physical = ready && s->attributes.physical;
	active = s->stream_active;
	raw_fault = s->buffered && s->buffer_fault;
	heading_fault = s->heading_buffered && s->heading_fault;
	spin_unlock_irqrestore(&c->state, flags);

	return sysfs_emit(buf,
		"schema=1 generation=%llu revision=%llu ready=%u physical=%u active=%u users=%u "
		"raw_fault=%u heading_fault=%u published=%llu quality=%llu malformed=%llu "
		"tick=%llu capture=%llu raw_drops=%llu heading_drops=%llu "
		"staged=%llu evicted=%llu\n",
		generation, revision, ready, physical, active, users, raw_fault, heading_fault,
		published, stats.quality, stats.malformed, stats.tick, stats.capture,
		stats.raw_drops, stats.heading_drops, stats.staged, stats.evicted);
}
static DEVICE_ATTR(ssc_stream_stats, 0400, ssc_stream_stats_show, NULL);

static struct attribute *ssc_iio_attrs[] = {
	&dev_attr_ssc_stream_stats.attr,
	&dev_attr_ssc_proximity_input_abi.attr, NULL,
};
static const struct attribute_group ssc_iio_attr_group = { .attrs = ssc_iio_attrs };

static const struct iio_info ssc_iio_info = {
	.read_raw_multi = ssc_read_raw_multi, .attrs = &ssc_iio_attr_group,
};

static ssize_t sampling_frequency_available_show(struct device *dev,
						 struct device_attribute *attr, char *buf)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));
	struct ssc_controller *c = s->controller;
	u32 rates[UKE_SSC_RATES_MAX];
	unsigned int count = 0, i;
	unsigned long flags;
	ssize_t len = 0;

	spin_lock_irqsave(&c->state, flags);
	if (ssc_current(c) && s->ready && !s->attributes.stream_type) {
		count = s->attributes.rate_count;
		memcpy(rates, s->attributes.rate, count * sizeof(*rates));
	}
	spin_unlock_irqrestore(&c->state, flags);
	for (i = 0; i < count; i++) {
		s64 microhertz;
		u32 fractional;
		u64 whole;

		if (uke_ssc_fixed(rates[i], 1000000, &microhertz) || microhertz <= 0 ||
		    microhertz > (s64)INT_MAX * 1000000)
			continue;
		whole = div_u64_rem(microhertz, 1000000, &fractional);
		len += sysfs_emit_at(buf, len, "%s%llu.%06u", len ? " " : "", whole, fractional);
	}
	if (!len)
		return -ENODEV;
	return len + sysfs_emit_at(buf, len, "\n");
}
static DEVICE_ATTR_RO(sampling_frequency_available);

#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
static ssize_t timestamp_at_acquisition_show(struct device *dev,
					     struct device_attribute *attr, char *buf)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));

	return sysfs_emit(buf, "%u\n", READ_ONCE(s->timestamp_at_acquisition));
}

static ssize_t timestamp_at_acquisition_store(struct device *dev,
					      struct device_attribute *attr,
					      const char *buf, size_t count)
{
	struct iio_dev *iio = dev_to_iio_dev(dev);
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	bool enabled;

	if (kstrtobool(buf, &enabled))
		return -EINVAL;
	if (enabled && arch_timer_get_cntfrq() != SSC_QTIMER_FREQUENCY)
		return -EOPNOTSUPP;
	if (!iio_device_claim_direct(iio))
		return -EBUSY;
	WRITE_ONCE(s->timestamp_at_acquisition, enabled);
	iio_device_release_direct(iio);
	return count;
}
static DEVICE_ATTR_RW(timestamp_at_acquisition);
#endif

static ssize_t ssc_batch_period_us_show(struct device *dev, struct device_attribute *attr,
					char *buf)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));

	return sysfs_emit(buf, "%u\n", READ_ONCE(s->batch_us));
}

static ssize_t ssc_batch_period_us_store(struct device *dev, struct device_attribute *attr,
					 const char *buf, size_t count)
{
	struct iio_dev *iio = dev_to_iio_dev(dev);
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);
	struct ssc_controller *c = s->controller;
	unsigned long flags;
	u32 period;
	int ret;

	ret = kstrtou32(buf, 10, &period);
	if (ret)
		return ret;
	if (!iio_device_claim_direct(iio))
		return -EBUSY;
	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	if (s->stream_active || s->stream_users || s->need_stop)
		ret = -EBUSY;
	else if (period && !ssc_current(c))
		ret = -ENODEV;
	else
		ret = ssc_batch_check(s, period);
	if (!ret)
		WRITE_ONCE(s->batch_us, period);
	spin_unlock_irqrestore(&c->state, flags);
	mutex_unlock(&c->control);
	iio_device_release_direct(iio);
	return ret ? ret : (ssize_t)count;
}
static DEVICE_ATTR(ssc_batch_period_us, 0600, ssc_batch_period_us_show, ssc_batch_period_us_store);

static ssize_t ssc_gyro_delivery_show(struct device *dev, struct device_attribute *attr,
				      char *buf)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));
	struct ssc_controller *c = s->controller;
	struct ssc_gyro_delivery d = {};
	unsigned long flags;
	u32 fifo = 0, period = 0;
	u64 generation, revision;
	bool active;

	spin_lock_irqsave(&c->state, flags);
	generation = c->generation;
	revision = s->revision;
	active = ssc_current(c) && s->ready && s->stream_active;
	if (ssc_current(c) && s->ready)
		fifo = s->attributes.fifo_depth;
	if (active) {
		d = c->gyro;
		if (s->buffered)
			period = s->batch_us;
	}
	spin_unlock_irqrestore(&c->state, flags);
	return sysfs_emit(buf,
		"schema=1 generation=%llu revision=%llu active=%u fifo=%u period_us=%u "
		"rate_valid=%u rate_uhz=%llu watermark_valid=%u watermark=%u "
		"reports=%llu samples=%llu multi=%llu peak=%u bad_config=%llu\n",
		generation, revision, active, fifo, period, d.config.have_rate,
		d.config.rate_uhz, d.config.have_watermark, d.config.watermark,
		d.reports, d.samples, d.multi, d.peak, d.bad_config);
}
static DEVICE_ATTR(ssc_gyro_delivery, 0400, ssc_gyro_delivery_show, NULL);

static ssize_t ssc_capture_stats_show(struct device *dev, struct device_attribute *attr,
				      char *buf)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(dev_to_iio_dev(dev));
	struct ssc_controller *c = s->controller;
	struct ssc_stream_stats stats;
	unsigned long flags;
	u64 generation, revision;

	spin_lock_irqsave(&c->state, flags);
	stats = s->stats;
	generation = c->generation;
	revision = s->revision;
	spin_unlock_irqrestore(&c->state, flags);

	return sysfs_emit(buf, "schema=1 generation=%llu revision=%llu retry=%llu recovered=%llu "
			  "wide=%llu future=%llu expired=%llu capture=%llu\n",
			  generation, revision, stats.retry, stats.recovered, stats.wide,
			  stats.future, stats.expired, stats.capture);
}
static DEVICE_ATTR(ssc_capture_stats, 0400, ssc_capture_stats_show, NULL);

static struct attribute *ssc_gyro_attrs[] = {
	&dev_attr_ssc_batch_period_us.attr,
	&dev_attr_ssc_gyro_delivery.attr,
	&dev_attr_ssc_capture_stats.attr,
	&dev_attr_ssc_stream_stats.attr,
	&dev_attr_ssc_proximity_input_abi.attr,
	&dev_attr_sampling_frequency_available.attr,
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
	&dev_attr_timestamp_at_acquisition.attr,
#endif
	NULL,
};
static const struct attribute_group ssc_gyro_attr_group = { .attrs = ssc_gyro_attrs };

static const struct iio_info ssc_gyro_iio_info = {
	.read_raw_multi = ssc_read_raw_multi,
	.write_raw = ssc_write_gyro_rate,
	.attrs = &ssc_gyro_attr_group,
};
static struct attribute *ssc_gravity_attrs[] = {
	&dev_attr_ssc_stream_stats.attr,
	&dev_attr_ssc_proximity_input_abi.attr,
#if defined(CONFIG_ARM64) && defined(CONFIG_ARM_ARCH_TIMER)
	&dev_attr_timestamp_at_acquisition.attr,
#endif
	NULL,
};
static const struct attribute_group ssc_gravity_attr_group = { .attrs = ssc_gravity_attrs };

static const struct iio_info ssc_gravity_iio_info = {
	.read_raw_multi = ssc_read_raw_multi,
	.attrs = &ssc_gravity_attr_group,
};

static const struct iio_buffer_setup_ops ssc_buffer_ops = {
	.postenable = ssc_buffer_enable, .predisable = ssc_buffer_disable,
};
static const unsigned long ssc_xyz_masks[] = { 7, 0 };
static const unsigned long ssc_gravity_masks[] = { 63, 0 };
static const unsigned long ssc_flicker_masks[] = {
	GENMASK(SSC_FLICKER_CHANNELS - 1, 0),
	GENMASK(SSC_FLICKER_WAVE_SCAN_INDEX + SSC_FLICKER_WAVE_SCAN_CHANNELS - 1,
		SSC_FLICKER_WAVE_SCAN_INDEX),
	0,
};
static const unsigned long ssc_scalar_masks[] = { 1, 0 };

static void ssc_close_client(struct ssc_controller *c)
{
	unsigned long flags;
	bool open;
	unsigned int i;

	lockdep_assert_held(&c->control);
	spin_lock_irqsave(&c->state, flags);
	open = c->client_open;
	c->client_open = c->client_known = false;
	c->pending = false;
	ssc_pending_clear(&c->staged);
	ssc_dual_reset_locked(c, -ENOTCONN);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];

		s->ready = s->stream_active = false;
		if (s->description->kind >= SSC_SIGNIFICANT)
			s->stream_users &= ~SSC_STREAM_FEATURE;
		s->error = -ENOTCONN;
		s->ticks = s->wave_ticks = 0;
		memset(s->sample, 0, sizeof(s->sample));
		complete_all(&s->metadata_done);
		ssc_sample_invalidate_locked(s);
	}
	spin_unlock_irqrestore(&c->state, flags);
	if (open)
		qmi_handle_release(&c->client);
}

static int ssc_dual_reconcile(struct ssc_controller *c);

static void ssc_reconcile(struct work_struct *work)
{
	struct ssc_controller *c = container_of(work, struct ssc_controller, reconcile);
	const struct uke_ssc_suid lookup = { 0xababababababababULL, 0xababababababababULL };
	struct sockaddr_qrtr peer;
	unsigned long flags;
	unsigned int i;
	bool recreate, allowed;
	u64 generation;
	int ret;

	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	allowed = !c->removed && !c->paused && !c->lookup_fault && c->endpoint_count == 1;
	recreate = !ssc_current(c);
	generation = c->generation;
	if (allowed)
		peer = list_first_entry(&c->endpoints, struct ssc_endpoint, list)->address;
	spin_unlock_irqrestore(&c->state, flags);
	if (recreate)
		ssc_close_client(c);
	if (!allowed)
		goto out;
	if (recreate) {
		ret = qmi_handle_init(&c->client, SSC_QMI_REPORT_MAX, &ssc_client_ops, NULL);
		if (ret) {
			ssc_record_failure(c, generation, SSC_FAILURE_CLIENT, ret);
			goto out;
		}
		spin_lock_irqsave(&c->state, flags);
		c->client_open = true;
		c->client_generation = generation;
		c->peer = peer;
		for (i = 0; i < SSC_SENSOR_COUNT; i++) {
			c->sensor[i].have_suid = false;
			c->sensor[i].need_metadata = c->sensor[i].need_apply = false;
			c->sensor[i].need_stop = false;
		}
		spin_unlock_irqrestore(&c->state, flags);
		for (i = 0; i < SSC_SENSOR_COUNT; i++) {
			if (!c->sensor[i].declared)
				continue;
			ret = ssc_request(c, NULL, UKE_SSC_LOOKUP, lookup,
					  c->sensor[i].description->datatype, 0, 0);
			if (ret == -EREMOTEIO && i >= SSC_LEGACY_COUNT)
				continue;
			if (ret) {
				ssc_record_failure(c, generation, SSC_FAILURE_LOOKUP, ret);
				ssc_close_client(c);
				goto out;
			}
		}
	}
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		struct ssc_sensor *s = &c->sensor[i];
		struct uke_ssc_suid uid;
		bool metadata, apply, ready, buffered, stop;
		u64 revision;

		spin_lock_irqsave(&c->state, flags);
		metadata = ssc_current(c) && s->have_suid && s->need_metadata;
		stop = s->need_stop;
		uid = s->suid;
		revision = s->revision;
		s->need_metadata = false;
		if (metadata)
			reinit_completion(&s->metadata_done);
		spin_unlock_irqrestore(&c->state, flags);
		if (stop)
			ssc_stop(s);
		if (metadata) {
			ret = ssc_request(c, s, UKE_SSC_ATTRIBUTES, uid, NULL, 0, 0);
			if (!ret && !wait_for_completion_timeout(&s->metadata_done, SSC_TIMEOUT))
				ret = -ETIMEDOUT;
			if (!ret) {
				spin_lock_irqsave(&c->state, flags);
				ret = s->ready ? 0 : s->error;
				spin_unlock_irqrestore(&c->state, flags);
			}
			if (i < SSC_LEGACY_COUNT)
				ssc_record_failure(c, generation, SSC_FAILURE_ATTRIBUTES, ret);
		}
		spin_lock_irqsave(&c->state, flags);
		ready = ssc_current(c) && s->ready && s->revision == revision;
		apply = s->need_apply;
		s->need_apply = false;
		buffered = ssc_stream_wanted(s) != 0;
		/* Restore pair demand after its current Hall/metadata snapshot has
		 * selected the required streams; retain all independent raw owners.
		 */
		if (c->dual.reset_pending && (i == SSC_FRONT_LIGHT || i == SSC_REAR_LIGHT))
			buffered = (ssc_stream_wanted(s) & ~SSC_STREAM_DUAL) != 0;
		spin_unlock_irqrestore(&c->state, flags);
		if (ready && !s->registered && s->description->kind < SSC_SIGNIFICANT) {
			ret = iio_device_register(s->iio);
			if (ret) {
				ssc_record_failure(c, generation, SSC_FAILURE_REGISTRATION, ret);
				continue;
			}
			if (i == SSC_REAR_LIGHT && c->dual.iio)
				c->dual.rear_attr = sysfs_get_dirent(s->iio->dev.kobj.sd,
								    "in_illuminance_raw");
			spin_lock_irqsave(&c->state, flags);
			s->registered = true;
			spin_unlock_irqrestore(&c->state, flags);
		}
		if (ready && s->heading_iio && !s->heading_registered) {
			ret = iio_device_register(s->heading_iio);
			if (ret) {
				ssc_record_failure(c, generation, SSC_FAILURE_REGISTRATION, ret);
			} else {
				spin_lock_irqsave(&c->state, flags);
				s->heading_registered = true;
				spin_unlock_irqrestore(&c->state, flags);
			}
		}
		if (ready && apply && buffered && s->description->kind < SSC_SIGNIFICANT)
			ssc_start(s);
	}
	ssc_dual_reconcile(c);
out:
	mutex_unlock(&c->control);
	ret = ssc_proximity_register(c);
	if (ret)
		dev_warn_ratelimited(c->dev, "Proximity input registration failed: %d\n", ret);
}

static const struct iio_mount_matrix *
ssc_get_mount_matrix(const struct iio_dev *iio, const struct iio_chan_spec *channel)
{
	struct ssc_sensor *s = *(struct ssc_sensor **)iio_priv(iio);

	return &s->mount_matrix;
}

static const struct iio_chan_spec_ext_info ssc_mount_matrix_info[] = {
	IIO_MOUNT_MATRIX(IIO_SHARED_BY_TYPE, ssc_get_mount_matrix),
	{},
};

static int ssc_read_mount_matrix(struct ssc_controller *c, struct ssc_sensor *s,
				 struct device_node *node)
{
	struct iio_mount_matrix matrix;
	const int elements = ARRAY_SIZE(matrix.rotation);
	unsigned int i;
	int ret;

	/* Absence is unknown, rather than an invented identity rotation. */
	if (!of_find_property(node, "mount-matrix", NULL))
		return 0;
	if (s->description->kind != SSC_ACCEL && s->description->kind != SSC_GRAVITY)
		return -EINVAL;
	ret = of_property_count_strings(node, "mount-matrix");
	if (ret != elements)
		return ret < 0 ? ret : -EINVAL;
	ret = of_property_read_string_array(node, "mount-matrix", matrix.rotation,
					  elements);
	if (ret != elements)
		return ret < 0 ? ret : -EINVAL;
	/* Own the strings independently of a dynamically removed firmware node. */
	for (i = 0; i < ARRAY_SIZE(matrix.rotation); i++) {
		matrix.rotation[i] = devm_kstrdup(c->dev, matrix.rotation[i], GFP_KERNEL);
		if (!matrix.rotation[i])
			return -ENOMEM;
	}
	s->mount_matrix = matrix;
	s->has_mount_matrix = true;
	return 0;
}

static int ssc_allocate_flicker_channels(struct ssc_controller *c,
					 struct ssc_sensor *s)
{
	static const struct iio_chan_spec waveform[] = {
		{
			.type = IIO_INTENSITY,
			.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
			.scan_type = { .sign = 's', .realbits = 32, .storagebits = 32,
				       .repeat = SSC_FLICKER_WAVE_SCAN_VALUES,
				       .endianness = IIO_CPU },
		},
		{ .type = IIO_COUNT, .indexed = 1, .channel = 7,
		  .scan_type = { .sign = 'u', .realbits = 32, .storagebits = 32,
				 .endianness = IIO_CPU } },
		{ .type = IIO_COUNT, .indexed = 1, .channel = 8,
		  .scan_type = { .sign = 's', .realbits = 32, .storagebits = 32,
				 .endianness = IIO_CPU } },
		{ .type = IIO_COUNT, .indexed = 1, .channel = 9,
		  .scan_type = { .sign = 's', .realbits = 32, .storagebits = 32,
				 .endianness = IIO_CPU } },
		{ .type = IIO_COUNT, .indexed = 1, .channel = 10,
		  .scan_type = { .sign = 'u', .realbits = 32, .storagebits = 32,
				 .endianness = IIO_CPU } },
		{ .type = IIO_COUNT, .indexed = 1, .channel = 11,
		  .scan_type = { .sign = 'u', .realbits = 64, .storagebits = 64,
				 .endianness = IIO_CPU } },
	};
	const unsigned int count = ARRAY_SIZE(s->channel) + ARRAY_SIZE(waveform);
	struct iio_chan_spec *channels;
	unsigned int i;

	BUILD_BUG_ON(ARRAY_SIZE(s->channel) != SSC_FLICKER_WAVE_SCAN_INDEX);
	BUILD_BUG_ON(ARRAY_SIZE(waveform) != SSC_FLICKER_WAVE_SCAN_CHANNELS);
	BUILD_BUG_ON(UKE_SSC_FLICKER_WAVE_MAX > SSC_FLICKER_WAVE_SCAN_VALUES);

	channels = devm_kcalloc(c->dev, count, sizeof(*channels), GFP_KERNEL);
	if (!channels)
		return -ENOMEM;
	s->wave_scan = devm_kzalloc(c->dev, sizeof(*s->wave_scan), GFP_KERNEL);
	if (!s->wave_scan)
		return -ENOMEM;
	memcpy(channels, s->channel, sizeof(s->channel));
	for (i = 0; i < ARRAY_SIZE(waveform); i++) {
		unsigned int index = SSC_FLICKER_WAVE_SCAN_INDEX + i;

		channels[index] = waveform[i];
		channels[index].scan_index = index;
	}
	s->iio->num_channels = count;
	s->iio->channels = channels;
	return 0;
}

static int ssc_allocate_iio(struct ssc_controller *c, struct ssc_sensor *s)
{
	struct iio_dev *iio;
	unsigned int count = s->description->kind == SSC_QUATERNION ? 1 :
		ssc_sample_channels(s->description), i;
	int ret;
	const enum iio_modifier axis[] = { IIO_MOD_X, IIO_MOD_Y, IIO_MOD_Z };
	const enum iio_modifier linear_axis[] = {
		IIO_MOD_LINEAR_X, IIO_MOD_LINEAR_Y, IIO_MOD_LINEAR_Z,
	};

	iio = devm_iio_device_alloc(c->dev, sizeof(struct ssc_sensor *));
	if (!iio)
		return -ENOMEM;
	if (s->node)
		device_set_node(&iio->dev, of_fwnode_handle(s->node));
	*(struct ssc_sensor **)iio_priv(iio) = s;
	s->iio = iio;
	for (i = 0; i < count; i++) {
		s->channel[i] = (struct iio_chan_spec){
			.type = s->description->channel, .address = i, .scan_index = i,
			.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
			.scan_type = { .sign = 's', .realbits = 64, .storagebits = 64, .endianness = IIO_CPU },
		};
		if (s->description->kind == SSC_QUATERNION) {
			s->channel[i].modified = 1;
			s->channel[i].channel2 = IIO_MOD_QUATERNION;
			s->channel[i].scan_type.repeat = 4;
		} else if (s->description->kind == SSC_FLICKER) {
			s->channel[i].indexed = 1;
			s->channel[i].channel = i;
		} else if (count >= 3) {
			s->channel[i].modified = 1;
			s->channel[i].channel2 = axis[i % 3];
			if (s->description->kind == SSC_GRAVITY && i >= 3) {
				s->channel[i].type = IIO_ACCEL;
				s->channel[i].channel2 = linear_axis[i - 3];
			}
			if (s->has_mount_matrix)
				s->channel[i].ext_info = ssc_mount_matrix_info;
		}
		if (s->description->multiplier != 1)
			s->channel[i].info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE);
		if (s->description->kind == SSC_GYRO)
			s->channel[i].info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ);
	}
	s->channel[count] = IIO_CHAN_SOFT_TIMESTAMP(count);
	iio->name = s->description->name;
	if (s->description->kind == SSC_GYRO)
		iio->info = &ssc_gyro_iio_info;
	else if (s->description->kind == SSC_GRAVITY && s->has_mount_matrix)
		iio->info = &ssc_gravity_iio_info;
	else
		iio->info = &ssc_iio_info;
	iio->modes = INDIO_DIRECT_MODE;
	iio->channels = s->channel;
	if (s->description->kind == SSC_COLOR_TEMPERATURE) {
		/* This source provides one scalar, with no public Kelvin scale. */
		iio->num_channels = 1;
		return 0;
	}
	iio->num_channels = count + 1;
	if (s->description->kind == SSC_FLICKER) {
		ret = ssc_allocate_flicker_channels(c, s);
		if (ret)
			return ret;
		iio->available_scan_masks = ssc_flicker_masks;
	} else {
		iio->available_scan_masks = count == 6 ? ssc_gravity_masks :
			count == 3 ? ssc_xyz_masks : ssc_scalar_masks;
	}
	ret = devm_iio_kfifo_buffer_setup(c->dev, iio, &ssc_buffer_ops);
	if (!ret && (iio->info == &ssc_gyro_iio_info || iio->info == &ssc_gravity_iio_info))
		iio->buffer->batch_reads = true;
	return ret;
}

/* All pair state and buffer publication use c->state, like the raw channels.
 * No input callback or indication waits for QMI or takes c->control.
 */
static void ssc_dual_publish_locked(struct ssc_dual_light *d, s64 value)
{
	s64 scan[2] = {};

	if (d->result_valid && d->result == value)
		return;
	d->result = value;
	d->result_valid = true;
	d->error = 0;
	d->result_sequence++;
	if (d->buffered && d->registered) {
		scan[0] = value;
		iio_push_to_buffers_with_ts(d->iio, scan, sizeof(scan), iio_get_time_ns(d->iio));
	}
	wake_up_all(&d->sample_wait);
}

static void ssc_dual_dim(struct work_struct *work)
{
	struct ssc_dual_light *d = container_of(to_delayed_work(work),
						struct ssc_dual_light, dim_work);
	struct ssc_controller *c = container_of(d, struct ssc_controller, dual);
	unsigned long flags;
	u64 now;

	spin_lock_irqsave(&c->state, flags);
	now = ktime_to_ms(ktime_get_boottime());
	if (ssc_current(c) && d->buffered && !d->buffer_fault && d->pair.active &&
	    !d->reset_pending && (d->pair.valid & 1U) && d->history.dim_until &&
	    !(d->lid_known && d->lid_closed)) {
		if (now < d->history.dim_until)
			mod_delayed_work(c->workqueue, &d->dim_work,
					 msecs_to_jiffies(d->history.dim_until - now));
		else
			ssc_dual_publish_locked(d, uke_front_sample(&d->history, now,
						ktz8866_uke_light_state(), d->pair.micro_lux[0]));
	}
	spin_unlock_irqrestore(&c->state, flags);
}

static void ssc_dual_feed_locked(struct ssc_sensor *s)
{
	struct ssc_controller *c = s->controller;
	struct ssc_dual_light *d = &c->dual;
	unsigned int side;
	u64 now;
	s64 value;
	int ret;

	if (s == &c->sensor[SSC_FRONT_LIGHT])
		side = UKE_SSC_LIGHT_FRONT;
	else if (s == &c->sensor[SSC_REAR_LIGHT])
		side = UKE_SSC_LIGHT_REAR;
	else
		return;
	if (!ssc_current(c) || !d->pair.active || d->reset_pending ||
	    (!d->direct && !d->buffered) || d->buffer_fault ||
	    !s->ready || !s->stream_active || s->error || !s->ticks)
		return;
	if (side == UKE_SSC_LIGHT_FRONT && d->front_needs_fresh) {
		if (s->sample_sequence <= d->front_floor_sequence)
			return;
		d->front_needs_fresh = false;
	}
	if (s->ticks <= d->pair.ticks[side] || s->sample[0] < 0)
		return;
	now = ktime_to_ms(ktime_get_boottime());
	ret = uke_ssc_light_update(&d->pair, d->epoch, side, s->ticks,
				   s->sample[0], &value);
	if (!(d->lid_known && d->lid_closed)) {
		if (side == UKE_SSC_LIGHT_REAR) {
			s64 rear = s->sample[0];

			uke_rear_sample(&d->history, now, rear);
			/* A face-down tablet can drive an external monitor.
			 * Signal meaningful rear changes without raising DSI lux.
			 */
			if (!d->rear_seen || uke_light_distance(rear, d->rear_notified) >
			    d->rear_notified / 10 + 500000) {
				d->rear_notified = rear;
				d->rear_seen = true;
				if (d->rear_attr)
					sysfs_notify_dirent(d->rear_attr);
			}
			return;
		}
		if (ret < 0)
			return;
		value = uke_front_sample(&d->history, now, ktz8866_uke_light_state(),
					 s->sample[0]);
		if (d->buffered && d->history.dim_until > now)
			mod_delayed_work(c->workqueue, &d->dim_work,
					 msecs_to_jiffies(d->history.dim_until - now));
	} else if (ret != 1) {
		return;
	}
	ssc_dual_publish_locked(d, value);
}

static unsigned int ssc_dual_streams(struct ssc_controller *c)
{
	struct ssc_sensor *rear = &c->sensor[SSC_REAR_LIGHT];

	lockdep_assert_held(&c->state);
	if (c->dual.lid_known && c->dual.lid_closed)
		return 2U;
	return rear->ready && rear->registered && !rear->need_stop ? 3U : 1U;
}

/* Called with control held. Each blocking request is surrounded by current
 * metadata/Hall checks. A changed Hall snapshot queues another reconciliation;
 * it never publishes a half-selected pair.
 */
static int ssc_dual_reconcile(struct ssc_controller *c)
{
	struct ssc_dual_light *d = &c->dual;
	unsigned long flags;
	unsigned int required, i;
	u64 revision;
	bool wanted, ready, active;
	int ret = 0;

	lockdep_assert_held(&c->control);
	if (!d->iio)
		return 0;
	spin_lock_irqsave(&c->state, flags);
	required = ssc_dual_streams(c);
	ready = ssc_current(c);
	for (i = 0; i < 2; i++)
		if (required & BIT(i))
			ready &= c->sensor[SSC_FRONT_LIGHT + i].ready &&
				 c->sensor[SSC_FRONT_LIGHT + i].registered;
	spin_unlock_irqrestore(&c->state, flags);
	if (!d->registered && ready) {
		ret = iio_device_register(d->iio);
		if (ret)
			return ret;
		spin_lock_irqsave(&c->state, flags);
		d->registered = true;
		spin_unlock_irqrestore(&c->state, flags);
	}
	spin_lock_irqsave(&c->state, flags);
	wanted = d->direct || (d->buffered && !d->buffer_fault);
	required = ssc_dual_streams(c);
	revision = d->lid_revision;
	ready = ssc_current(c);
	for (i = 0; i < 2; i++)
		if (required & BIT(i))
			ready &= c->sensor[SSC_FRONT_LIGHT + i].ready &&
				 !c->sensor[SSC_FRONT_LIGHT + i].need_stop;
	if (!wanted || !ready)
		ssc_dual_reset_locked(c, ready ? -ENODATA : -ENOTCONN);
	spin_unlock_irqrestore(&c->state, flags);
	for (i = 0; i < 2; i++) {
		struct ssc_sensor *s = &c->sensor[SSC_FRONT_LIGHT + i];
		bool held;

		spin_lock_irqsave(&c->state, flags);
		held = s->stream_users & SSC_STREAM_DUAL;
		spin_unlock_irqrestore(&c->state, flags);
		if (held && (!wanted || !ready || !(required & BIT(i)))) {
			ret = ssc_stream_put(s, SSC_STREAM_DUAL);
			if (ret)
				return ret;
		}
	}
	if (!wanted || !ready)
		return wanted ? -ENOTCONN : 0;
	/* Rear first, so closed mode never starts an occluded front sensor. */
	for (i = 0; i < 2; i++) {
		unsigned int side = 1U - i;
		struct ssc_sensor *s = &c->sensor[SSC_FRONT_LIGHT + side];
		bool held;

		if (!(required & BIT(side)))
			continue;
		spin_lock_irqsave(&c->state, flags);
		ready = ssc_current(c) && s->ready && !s->need_stop &&
			 revision == d->lid_revision;
		held = s->stream_users & SSC_STREAM_DUAL;
		active = s->stream_active;
		spin_unlock_irqrestore(&c->state, flags);
		if (!ready)
			return -EAGAIN;
		ret = held ? (active ? 0 : ssc_start(s)) :
			ssc_stream_get(s, SSC_STREAM_DUAL);
		if (ret)
			return ret;
	}
	spin_lock_irqsave(&c->state, flags);
	ready = ssc_current(c) && revision == d->lid_revision;
	for (i = 0; i < 2; i++)
		if (required & BIT(i)) {
			struct ssc_sensor *s = &c->sensor[SSC_FRONT_LIGHT + i];

			ready &= s->ready && s->stream_active && !s->error;
		}
	if (!ready) {
		ssc_dual_reset_locked(c, -EAGAIN);
		ret = -EAGAIN;
	} else if (!d->pair.active || d->reset_pending) {
		uke_ssc_light_end(&d->pair);
		if (d->epoch == U64_MAX) {
			d->buffer_fault = d->buffered;
			ret = -EOVERFLOW;
		} else {
			d->epoch++;
			ret = uke_ssc_light_begin(&d->pair, d->epoch,
						 d->lid_known, d->lid_closed);
		}
		if (!ret) {
			d->reset_pending = false;
			d->result_valid = false;
			d->error = -EAGAIN;
			if (required & 2U)
				ssc_dual_feed_locked(&c->sensor[SSC_REAR_LIGHT]);
			if (required & 1U)
				ssc_dual_feed_locked(&c->sensor[SSC_FRONT_LIGHT]);
		} else {
			d->error = ret;
			wake_up_all(&d->sample_wait);
			ssc_schedule_locked(c);
		}
	}
	spin_unlock_irqrestore(&c->state, flags);
	return ret;
}

static int ssc_dual_status_locked(struct ssc_controller *c, u64 epoch)
{
	struct ssc_dual_light *d = &c->dual;

	lockdep_assert_held(&c->state);
	if (!ssc_current(c) || !d->pair.active || d->reset_pending || d->epoch != epoch)
		return d->error ? d->error : -ENOTCONN;
	if (d->result_valid)
		return d->error;
	return -EINPROGRESS;
}

static bool ssc_dual_wait_done(struct ssc_controller *c, u64 epoch)
{
	unsigned long flags;
	bool done;

	spin_lock_irqsave(&c->state, flags);
	done = ssc_dual_status_locked(c, epoch) != -EINPROGRESS;
	spin_unlock_irqrestore(&c->state, flags);
	return done;
}

static int ssc_dual_read_raw(struct iio_dev *iio, const struct iio_chan_spec *channel,
			     int *val, int *val2, long mask)
{
	struct ssc_controller *c = *(struct ssc_controller **)iio_priv(iio);
	struct ssc_dual_light *d = &c->dual;
	unsigned long flags;
	s64 value = 0;
	u64 epoch;
	int ret, stop_ret;

	if (mask == IIO_CHAN_INFO_SCALE) {
		*val = 0;
		*val2 = 1;
		return IIO_VAL_INT_PLUS_MICRO;
	}
	if (mask != IIO_CHAN_INFO_RAW || channel->address)
		return -EINVAL;
	if (!iio_device_claim_direct(iio))
		return -EBUSY;
	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	d->direct = true;
	spin_unlock_irqrestore(&c->state, flags);
	ret = ssc_dual_reconcile(c);
	if (!ret) {
		spin_lock_irqsave(&c->state, flags);
		epoch = d->epoch;
		ret = ssc_dual_status_locked(c, epoch);
		spin_unlock_irqrestore(&c->state, flags);
		if (ret == -EINPROGRESS) {
			mutex_unlock(&c->control);
			ret = wait_event_timeout(d->sample_wait, ssc_dual_wait_done(c, epoch),
						 SSC_TIMEOUT) ? 0 : -ETIMEDOUT;
			mutex_lock(&c->control);
		}
		spin_lock_irqsave(&c->state, flags);
		if (!ret)
			ret = ssc_dual_status_locked(c, epoch);
		if (!ret)
			value = d->result;
		spin_unlock_irqrestore(&c->state, flags);
	}
	spin_lock_irqsave(&c->state, flags);
	d->direct = false;
	spin_unlock_irqrestore(&c->state, flags);
	stop_ret = ssc_dual_reconcile(c);
	if (!ret)
		ret = stop_ret;
	spin_lock_irqsave(&c->state, flags);
	if (!ret && !ssc_current(c))
		ret = -ENOTCONN;
	spin_unlock_irqrestore(&c->state, flags);
	mutex_unlock(&c->control);
	iio_device_release_direct(iio);
	if (ret)
		return ret;
	iio_val_s64_decompose(value, val, val2);
	return IIO_VAL_INT_64;
}

static int ssc_dual_buffer_enable(struct iio_dev *iio)
{
	struct ssc_controller *c = *(struct ssc_controller **)iio_priv(iio);
	struct ssc_dual_light *d = &c->dual;
	unsigned long flags;
	int ret;

	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	if (d->buffered) {
		spin_unlock_irqrestore(&c->state, flags);
		mutex_unlock(&c->control);
		return -EBUSY;
	}
	d->buffered = true;
	d->buffer_fault = false;
	spin_unlock_irqrestore(&c->state, flags);
	ret = ssc_dual_reconcile(c);
	if (ret) {
		spin_lock_irqsave(&c->state, flags);
		d->buffered = false;
		spin_unlock_irqrestore(&c->state, flags);
		ssc_dual_reconcile(c);
	}
	mutex_unlock(&c->control);
	return ret;
}

static int ssc_dual_buffer_disable(struct iio_dev *iio)
{
	struct ssc_controller *c = *(struct ssc_controller **)iio_priv(iio);
	unsigned long flags;
	int ret;

	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	c->dual.buffered = false;
	spin_unlock_irqrestore(&c->state, flags);
	ret = ssc_dual_reconcile(c);
	mutex_unlock(&c->control);
	return ret;
}

static const struct iio_info ssc_dual_info = { .read_raw = ssc_dual_read_raw };
static const struct iio_buffer_setup_ops ssc_dual_buffer_ops = {
	.postenable = ssc_dual_buffer_enable, .predisable = ssc_dual_buffer_disable,
};

static void ssc_dual_lid_locked(struct ssc_controller *c, bool known, bool closed)
{
	struct ssc_dual_light *d = &c->dual;
	bool was_closed = d->lid_known && d->lid_closed;

	if (d->lid_known == known && d->lid_closed == closed)
		return;
	d->lid_known = known;
	d->lid_closed = closed;
	d->lid_revision++;
	d->history = (struct uke_front_history){};
	d->rear_seen = false;
	if (was_closed && !(known && closed)) {
		d->front_needs_fresh = true;
		d->front_floor_sequence = c->sensor[SSC_FRONT_LIGHT].sample_sequence;
	}
	ssc_dual_reset_locked(c, -EAGAIN);
	ssc_schedule_locked(c);
}

static void ssc_dual_lid_event(struct input_handle *handle, unsigned int type,
			       unsigned int code, int value)
{
	struct ssc_controller *c = handle->handler->private;
	unsigned long flags;

	if (type != EV_SW || code != SW_LID || (value != 0 && value != 1))
		return;
	spin_lock_irqsave(&c->state, flags);
	if (!c->removed)
		ssc_dual_lid_locked(c, true, value);
	spin_unlock_irqrestore(&c->state, flags);
}

static void ssc_dual_lid_start(struct input_handle *handle)
{
	struct ssc_controller *c = handle->handler->private;
	struct input_dev *input = handle->dev;
	unsigned long flags;
	bool closed;

	/* The open default bit cannot distinguish an unreported switch. A
	 * positive closed bit is valid; open/unknown both require two ALS.
	 * A previously observed event also permits resync after input grab.
	 */
	spin_lock_irqsave(&input->event_lock, flags);
	closed = test_bit(SW_LID, input->sw);
	spin_lock(&c->state);
	if (!c->removed)
		ssc_dual_lid_locked(c, closed || c->dual.lid_known, closed);
	spin_unlock(&c->state);
	spin_unlock_irqrestore(&input->event_lock, flags);
}

static bool ssc_dual_lid_match(struct input_handler *handler, struct input_dev *input)
{
	struct ssc_controller *c = handler->private;

	return input->dev.parent && input->dev.parent->of_node == c->dual.lid_node;
}

static int ssc_dual_lid_connect(struct input_handler *handler, struct input_dev *input,
			      const struct input_device_id *id)
{
	struct ssc_controller *c = handler->private;
	struct input_handle *handle;
	int ret;

	(void)id;
	if (c->dual.connected)
		return -EBUSY;
	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;
	handle->dev = input;
	handle->handler = handler;
	handle->name = "uke-ssc-dual-light-lid";
	ret = input_register_handle(handle);
	if (ret)
		goto free_handle;
	ret = input_open_device(handle);
	if (ret)
		goto unregister;
	c->dual.connected = true;
	return 0;
unregister:
	input_unregister_handle(handle);
free_handle:
	kfree(handle);
	return ret;
}

static void ssc_dual_lid_disconnect(struct input_handle *handle)
{
	struct ssc_controller *c = handle->handler->private;
	unsigned long flags;

	input_close_device(handle);
	input_unregister_handle(handle);
	spin_lock_irqsave(&c->state, flags);
	c->dual.connected = false;
	ssc_dual_lid_locked(c, false, false);
	spin_unlock_irqrestore(&c->state, flags);
	kfree(handle);
}

static const struct input_device_id ssc_dual_lid_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT | INPUT_DEVICE_ID_MATCH_SWBIT,
		.evbit = { BIT_MASK(EV_SW) },
		.swbit = { BIT_MASK(SW_LID) },
	},
	{},
};

static void ssc_dual_put_lid(void *node)
{
	of_node_put(node);
}

static int ssc_dual_allocate(struct ssc_controller *c)
{
	struct ssc_dual_light *d = &c->dual;
	struct iio_dev *iio;
	struct device_node *node;
	u32 code;
	int ret;

	/* Optional explicit board relationship, never select a switch by name. */
	if (!of_find_property(c->dev->of_node, "lid-switch", NULL))
		return 0;
	if (of_property_count_u32_elems(c->dev->of_node, "lid-switch") != 1 ||
	    !c->sensor[SSC_FRONT_LIGHT].declared || !c->sensor[SSC_REAR_LIGHT].declared)
		return -EINVAL;
	node = of_parse_phandle(c->dev->of_node, "lid-switch", 0);
	if (!node || !of_device_is_available(node) ||
	    !of_device_is_compatible(node, "qcom,smp2p-switch") ||
	    of_property_read_u32(node, "linux,code", &code) || code != SW_LID) {
		of_node_put(node);
		return -EINVAL;
	}
	iio = devm_iio_device_alloc(c->dev, sizeof(struct ssc_controller *));
	if (!iio) {
		of_node_put(node);
		return -ENOMEM;
	}
	d->lid_node = node;
	ret = devm_add_action_or_reset(c->dev, ssc_dual_put_lid, node);
	if (ret)
		return ret;
	d->iio = iio;
	*(struct ssc_controller **)iio_priv(iio) = c;
	d->channel[0] = (struct iio_chan_spec) {
		.type = IIO_LIGHT, .scan_index = 0, .address = 0,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | BIT(IIO_CHAN_INFO_SCALE),
		.scan_type = { .sign = 's', .realbits = 64, .storagebits = 64, .endianness = IIO_CPU },
	};
	d->channel[1] = IIO_CHAN_SOFT_TIMESTAMP(1);
	iio->name = "uke-ssc-dual-light";
	iio->info = &ssc_dual_info;
	iio->modes = INDIO_DIRECT_MODE;
	iio->channels = d->channel;
	iio->num_channels = 2;
	iio->available_scan_masks = ssc_scalar_masks;
	d->lid_handler = (struct input_handler) {
		.private = c, .name = "uke-ssc-dual-light-lid", .passive_observer = true,
		.event = ssc_dual_lid_event, .start = ssc_dual_lid_start,
		.match = ssc_dual_lid_match, .connect = ssc_dual_lid_connect,
		.disconnect = ssc_dual_lid_disconnect, .id_table = ssc_dual_lid_ids,
	};
	return devm_iio_kfifo_buffer_setup(c->dev, iio, &ssc_dual_buffer_ops);
}

static int ssc_suspend(struct device *dev)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&c->state, flags);
	c->paused = true;
	ssc_invalidate_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
	cancel_work_sync(&c->reconcile);
	cancel_delayed_work_sync(&c->dual.dim_work);
	mutex_lock(&c->control);
	ssc_close_client(c);
	mutex_unlock(&c->control);
	return 0;
}

static int ssc_resume(struct device *dev)
{
	struct ssc_controller *c = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&c->state, flags);
	c->paused = false;
	ssc_schedule_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
	return 0;
}

static int ssc_link_supplier(struct device *consumer, struct device *supplier)
{
	int ret;

	/* Serialize the bound check and link creation against supplier unbind. */
	device_lock(supplier);
	if (!device_is_bound(supplier))
		ret = -EPROBE_DEFER;
	else if (!device_link_add(consumer, supplier, DL_FLAG_AUTOREMOVE_CONSUMER))
		ret = -ENOMEM;
	else
		ret = 0;
	device_unlock(supplier);
	return ret;
}

struct device *uke_ssc_flicker_link(struct device *consumer, struct device_node *node)
{
	struct platform_device *pdev;
	int ret;

	if (!of_device_is_compatible(node, "xiaomi,uke-ssc-iio") ||
	    !of_device_is_available(node))
		return ERR_PTR(-ENODEV);
	pdev = of_find_device_by_node(node);
	if (!pdev)
		return ERR_PTR(-EPROBE_DEFER);
	ret = ssc_link_supplier(consumer, &pdev->dev);
	if (ret) {
		put_device(&pdev->dev);
		return ERR_PTR(ret);
	}
	return &pdev->dev;
}
EXPORT_SYMBOL_GPL(uke_ssc_flicker_link);

static struct ssc_sensor *ssc_camera_flicker_sensor(struct ssc_controller *c)
{
	unsigned int i;

	for (i = 0; i < SSC_SENSOR_COUNT; i++)
		if (c->sensor[i].declared && c->sensor[i].description->kind == SSC_FLICKER)
			return &c->sensor[i];

	return NULL;
}

int uke_ssc_flicker_start(struct device *supplier, struct uke_ssc_flicker_sink *sink)
{
	struct ssc_controller *c = dev_get_drvdata(supplier);
	struct ssc_sensor *s;
	unsigned long flags;
	int ret;

	if (!sink || !sink->publish)
		return -EINVAL;
	s = ssc_camera_flicker_sensor(c);
	if (!s)
		return -ENODEV;

	mutex_lock(&c->control);
	ret = ssc_stream_get(s, SSC_STREAM_FLICKER_CAMERA);
	if (ret)
		goto unlock;

	spin_lock_irqsave(&c->state, flags);
	if (ssc_current(c) && s->ready && s->registered && s->stream_active)
		s->camera_flicker = sink;
	else
		ret = -ENODEV;
	spin_unlock_irqrestore(&c->state, flags);
	if (ret)
		ssc_stream_put(s, SSC_STREAM_FLICKER_CAMERA);
unlock:
	mutex_unlock(&c->control);
	return ret;
}
EXPORT_SYMBOL_GPL(uke_ssc_flicker_start);

void uke_ssc_flicker_stop(struct device *supplier, struct uke_ssc_flicker_sink *sink)
{
	struct ssc_controller *c = dev_get_drvdata(supplier);
	struct ssc_sensor *s = ssc_camera_flicker_sensor(c);
	unsigned long flags;
	bool owned;

	if (!s || !sink)
		return;
	mutex_lock(&c->control);
	spin_lock_irqsave(&c->state, flags);
	owned = s->camera_flicker == sink;
	if (owned)
		s->camera_flicker = NULL;
	spin_unlock_irqrestore(&c->state, flags);
	if (owned)
		ssc_stream_put(s, SSC_STREAM_FLICKER_CAMERA);
	mutex_unlock(&c->control);
}
EXPORT_SYMBOL_GPL(uke_ssc_flicker_stop);

/* Probe unwind and remove share one lifetime boundary. Invalidate before
 * withdrawing input/QMI callbacks; unregister readers outside control and
 * retain the queue until their buffer-disable callbacks have completed.
 */
static void ssc_shutdown(struct ssc_controller *c)
{
	unsigned long flags;
	unsigned int i;

	spin_lock_irqsave(&c->state, flags);
	c->removed = true;
	ssc_invalidate_locked(c);
	spin_unlock_irqrestore(&c->state, flags);
	if (c->dual.handler_registered) {
		input_unregister_handler(&c->dual.lid_handler);
		c->dual.handler_registered = false;
	}
	qmi_handle_release(&c->lookup);
	cancel_work_sync(&c->reconcile);
	cancel_delayed_work_sync(&c->dual.dim_work);
	mutex_lock(&c->control);
	ssc_close_client(c);
	mutex_unlock(&c->control);
	/* Never unregister while holding control: a reader may be waiting for it. */
	ssc_proximity_unregister(c);
	if (c->dual.registered)
		iio_device_unregister(c->dual.iio);
	sysfs_put(c->dual.rear_attr);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		if (c->sensor[i].heading_registered)
			iio_device_unregister(c->sensor[i].heading_iio);
		if (c->sensor[i].registered)
			iio_device_unregister(c->sensor[i].iio);
	}
	destroy_workqueue(c->workqueue);
}

static int ssc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct ssc_controller *c;
	struct device_node *adsp, *child;
	struct platform_device *supplier;
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,uke") || !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	if (of_property_count_u32_elems(dev->of_node, "remoteproc") != 1)
		return -EINVAL;
	adsp = of_parse_phandle(dev->of_node, "remoteproc", 0);
	if (!adsp || !of_device_is_available(adsp)) {
		of_node_put(adsp);
		return -EINVAL;
	}
	supplier = of_find_device_by_node(adsp);
	of_node_put(adsp);
	if (!supplier)
		return -EPROBE_DEFER;
	ret = ssc_link_supplier(dev, &supplier->dev);
	put_device(&supplier->dev);
	if (ret)
		return ret;
	c = devm_kzalloc(dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	c->dev = dev;
	mutex_init(&c->control);
	spin_lock_init(&c->state);
	init_waitqueue_head(&c->dual.sample_wait);
	INIT_DELAYED_WORK(&c->dual.dim_work, ssc_dual_dim);
	INIT_LIST_HEAD(&c->endpoints);
	INIT_WORK(&c->reconcile, ssc_reconcile);
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		c->sensor[i].controller = c;
		c->sensor[i].description = &ssc_descriptions[i];
		init_completion(&c->sensor[i].metadata_done);
		init_waitqueue_head(&c->sensor[i].sample_wait);
	}
	for_each_available_child_of_node(dev->of_node, child) {
		const char *datatype;

		if (of_property_read_string(child, "qcom,ssc-datatype", &datatype)) {
			of_node_put(child);
			return -EINVAL;
		}
		for (i = 0; i < SSC_SENSOR_COUNT; i++) {
			if (strcmp(datatype, ssc_descriptions[i].datatype))
				continue;
			if (c->sensor[i].declared) {
				of_node_put(child);
				return -EINVAL;
			}
			ret = ssc_read_mount_matrix(c, &c->sensor[i], child);
			if (ret) {
				of_node_put(child);
				return ret;
			}
			if (ssc_descriptions[i].kind == SSC_COLOR_TEMPERATURE) {
				u32 cells;

				if (of_property_read_u32(child, "#io-channel-cells", &cells) || cells)
					continue;
				/* A static boot-time child of the controller. */
				c->sensor[i].node = child;
			} else if (ssc_descriptions[i].kind == SSC_FLICKER) {
				c->sensor[i].node = child;
			}
			c->sensor[i].declared = true;
		}
	}
	for (i = 0; i < SSC_SENSOR_COUNT; i++) {
		if (i >= SSC_LEGACY_COUNT)
			c->sensor[i].declared = true;
		if (!c->sensor[i].declared || ssc_descriptions[i].kind >= SSC_SIGNIFICANT)
			continue;
		ret = ssc_allocate_iio(c, &c->sensor[i]);
		if (ret)
			return ret;
		ret = ssc_heading_allocate(c, &c->sensor[i]);
		if (ret)
			return ret;
	}
	ret = ssc_dual_allocate(c);
	if (ret)
		return ret;
	c->workqueue = alloc_ordered_workqueue("uke-ssc", WQ_FREEZABLE | WQ_MEM_RECLAIM);
	if (!c->workqueue)
		return -ENOMEM;
	ret = qmi_handle_init(&c->lookup, 0, &ssc_lookup_ops, NULL);
	if (ret)
		goto destroy_workqueue;
	platform_set_drvdata(pdev, c);
	if (c->dual.iio) {
		ret = input_register_handler(&c->dual.lid_handler);
		if (ret)
			goto release_lookup;
		c->dual.handler_registered = true;
	}
	ret = qmi_add_lookup(&c->lookup, SSC_SERVICE, 1, 0);
	if (ret)
		goto release_lookup;
	return 0;
release_lookup:
	ssc_shutdown(c);
	return ret;
destroy_workqueue:
	destroy_workqueue(c->workqueue);
	return ret;
}

static void ssc_remove(struct platform_device *pdev)
{
	struct ssc_controller *c = platform_get_drvdata(pdev);

	ssc_shutdown(c);
}

static DEFINE_SIMPLE_DEV_PM_OPS(ssc_pm_ops, ssc_suspend, ssc_resume);
static const struct of_device_id ssc_match[] = {
	{ .compatible = "xiaomi,uke-ssc-iio" }, {},
};
MODULE_DEVICE_TABLE(of, ssc_match);
static struct platform_driver ssc_driver = {
	.probe = ssc_probe, .remove = ssc_remove,
	.driver = {
		.name = "uke-ssc-iio", .of_match_table = ssc_match,
		.pm = pm_sleep_ptr(&ssc_pm_ops), .dev_groups = ssc_observation_groups,
	},
};
module_platform_driver(ssc_driver);
MODULE_DESCRIPTION("Xiaomi Uke firmware-owned SSC IIO transport");
MODULE_LICENSE("GPL");
