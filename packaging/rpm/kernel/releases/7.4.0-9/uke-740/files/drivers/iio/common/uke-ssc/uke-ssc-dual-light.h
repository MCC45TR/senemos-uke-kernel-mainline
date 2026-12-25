/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_SSC_DUAL_LIGHT_H
#define UKE_SSC_DUAL_LIGHT_H

#include <linux/errno.h>
#include <linux/types.h>

/* The direct reader opens a new SSC epoch for each read. Keep short-lived
 * optical history separate from sample validity. Never produce a value
 * without an admitted front measurement. All lux values are millionths.
 */
struct uke_front_history {
	u64 sampled_ms, rise_until, dim_until, rear_ms;
	s64 output, front, rear, reference, reflected;
	unsigned int code;
	bool valid, reference_valid;
};

static inline s64 uke_light_distance(s64 a, s64 b)
{
	return a > b ? a - b : b - a;
}

static inline void uke_rear_sample(struct uke_front_history *h, u64 now, s64 rear)
{
	if (h->valid && !h->reference_valid && now >= h->sampled_ms &&
	    now - h->sampled_ms <= 500) {
		h->reference = rear;
		h->reference_valid = true;
	}
	h->rear = rear;
	h->rear_ms = now;
}

/* The thresholds are noise/settling policy, not optical calibration.
 * Admit a large front-only step immediately. Suppress only a bounded
 * increase following a confirmed increase in the applied panel code.
 */
static inline s64 uke_front_sample(struct uke_front_history *h, u64 now,
				   u64 panel, s64 front)
{
	u64 changed = panel >> 16;
	unsigned int code = panel & 0xffff;
	bool rear_ok = h->rear_ms && now >= h->rear_ms && now - h->rear_ms <= 3000;
	s64 value = front, noise, limit;
	bool corroborated;

	if (!h->valid || now < h->sampled_ms || now - h->sampled_ms > 5000 ||
	    !code || !h->code) {
		h->reflected = 0;
		h->rise_until = h->dim_until = 0;
		goto accept;
	}

	noise = h->output / 25 + 250000;
	limit = h->output / 4 + 2000000;
	corroborated = front > h->front && front - h->front > noise &&
		rear_ok && h->reference_valid && h->rear > h->reference &&
		h->rear - h->reference > h->reference / 10 + 500000;
	if (code < h->code) {
		h->rise_until = 0;
		h->reflected = 0;
	} else if (code > h->code && changed >= h->sampled_ms && changed <= now) {
		h->rise_until = changed + 2000;
	}

	if (corroborated || front < h->output ||
	    (now > h->rise_until && uke_light_distance(front, h->front) > noise) ||
	    (front > h->output && front - h->output > limit)) {
		h->reflected = 0;
		h->rise_until = 0;
	} else if (now <= h->rise_until && rear_ok && h->reference_valid &&
		   uke_light_distance(h->rear, h->reference) <= h->reference / 10 + 500000 &&
		   front > h->front && front > h->output) {
		h->reflected = front - h->output;
	}
	if (front >= h->reflected)
		value -= h->reflected;

	/* A hand crossing the sensor should not cause an immediate blackout.
	 * The owner also expires the hold for on-change buffered streams.
	 */
	if (value < h->output / 3 && h->output > 2000000 &&
	    !(rear_ok && h->reference_valid && h->rear < h->reference / 2)) {
		if (!h->dim_until)
			h->dim_until = now + 1200;
		if (now < h->dim_until) {
			value = h->output;
			goto accept;
		}
	}
	h->dim_until = 0;
	if (uke_light_distance(value, h->output) <= noise)
		value = h->output;
accept:
	h->front = front;
	h->output = value;
	h->code = code;
	h->sampled_ms = now;
	h->valid = true;
	h->reference_valid = rear_ok;
	h->reference = h->rear;
	return value;
}

/* Measurement reduction only. The owner serializes access and admits SSC ACK,
 * metadata, sample status and channel units before calling these functions.
 * Acquisition epochs must advance across every stop/restart, including one
 * within the same DSP namespace. This state never requests or polls hardware.
 */
struct uke_ssc_light_pair {
	u64 epoch, ticks[2];
	s64 micro_lux[2], last_output;
	unsigned int valid;
	bool active, lid_known, lid_closed, have_output;
};

enum uke_ssc_light_side {
	UKE_SSC_LIGHT_FRONT,
	UKE_SSC_LIGHT_REAR,
};

static inline unsigned int
uke_ssc_light_required(const struct uke_ssc_light_pair *pair)
{
	return pair->lid_known && pair->lid_closed ? 2U : 3U;
}

/* 1: a new valid reading, 0: unchanged, negative: no valid output. */
static inline int uke_ssc_light_result(struct uke_ssc_light_pair *pair, s64 *out)
{
	unsigned int required = uke_ssc_light_required(pair);
	s64 value;

	if (!pair->active)
		return -ENODEV;
	/* The rear stream is advisory while the cover is open. */
	if (!(pair->valid & (required == 2U ? 2U : 1U)))
		return -EAGAIN;
	value = pair->micro_lux[required == 2U ? UKE_SSC_LIGHT_REAR : UKE_SSC_LIGHT_FRONT];
	if (pair->have_output && pair->last_output == value)
		return 0;
	pair->last_output = value;
	pair->have_output = true;
	*out = value;
	return 1;
}

static inline int uke_ssc_light_begin(struct uke_ssc_light_pair *pair,
				      u64 epoch, bool lid_known, bool lid_closed)
{
	if (!epoch || epoch <= pair->epoch || pair->active)
		return -EINVAL;
	*pair = (struct uke_ssc_light_pair) {
		.epoch = epoch, .active = true,
		.lid_known = lid_known, .lid_closed = lid_closed,
	};
	return 0;
}

static inline void uke_ssc_light_end(struct uke_ssc_light_pair *pair)
{
	u64 epoch = pair->epoch;

	/* Forget measurements while retaining the stale-epoch admission boundary. */
	*pair = (struct uke_ssc_light_pair) { .epoch = epoch };
}

static inline int uke_ssc_light_update(struct uke_ssc_light_pair *pair,
				       u64 epoch, unsigned int side,
				       u64 ticks, s64 micro_lux, s64 *out)
{
	if (side > UKE_SSC_LIGHT_REAR)
		return -EINVAL;
	if (!pair->active)
		return -ENODEV;
	if (epoch != pair->epoch || !ticks || ticks <= pair->ticks[side])
		return -ESTALE;
	/* An occluded front sensor cannot contribute to rear-only output. */
	if (!(uke_ssc_light_required(pair) & (1U << side))) {
		/* Retain the watermark so a late closed-cover indication cannot
		 * masquerade as the first fresh front sample after reopening.
		 */
		pair->ticks[side] = ticks;
		return 0;
	}
	if (micro_lux < 0)
		return -ERANGE;
	pair->ticks[side] = ticks;
	pair->micro_lux[side] = micro_lux;
	pair->valid |= 1U << side;
	return uke_ssc_light_result(pair, out);
}

/* The caller supplies an actual Hall input event or a verified initial state.
 * It reconciles the returned required mask in its serialized lifecycle worker.
 */
static inline int uke_ssc_light_lid(struct uke_ssc_light_pair *pair,
				    bool known, bool closed, s64 *out)
{
	unsigned int before = uke_ssc_light_required(pair);

	pair->lid_known = known;
	pair->lid_closed = closed;
	if (before == 2U && uke_ssc_light_required(pair) == 3U) {
		/* Wait for a new front indication after uncovering, never cached light. */
		pair->valid &= ~1U;
		pair->micro_lux[UKE_SSC_LIGHT_FRONT] = 0;
		pair->have_output = false;
	}
	return uke_ssc_light_result(pair, out);
}
#endif
