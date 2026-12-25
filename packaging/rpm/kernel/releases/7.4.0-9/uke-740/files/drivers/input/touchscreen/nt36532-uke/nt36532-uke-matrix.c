// SPDX-License-Identifier: GPL-2.0-or-later
/* Integer matrix processing for Uke THP frames with supplier-selected DT maps.
 * Uses a live startup baseline, local ascent and weighted electrode positions.
 * No userspace contact-core source or device-private reference is embedded.
 */
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include "nt36532-uke-matrix.h"

#define NVT_NOISE 40
#define NVT_NO_PARENT 0xffff
#define NVT_WET_NODE_FLOOR 100
#define NVT_WET_NEIGHBOR_DROP 500
#define NVT_WET_DENSE_EDGES 80
#define NVT_WET_CONFIRM_FRAMES 6
#define NVT_WET_HOLD_FRAMES 300
#define NVT_MAX_BLOB_NODES 80

#ifdef CONFIG_RUST
extern bool nvt_uke_edge_retry(const s32 *delta, u16 *work, size_t nodes,
				s32 floor, u16 limit);
extern u16 nvt_uke_edge_mask(const s32 *delta, u16 *work, size_t nodes,
			     const u16 *peaks, size_t count, s32 floor, u16 limit);
#endif

void nvt_uke_matrix_reset(struct nvt_uke_matrix *m)
{
	memset(m->reference, 0, sizeof(m->reference));
	m->samples = 0;
	m->quiet = 0;
	m->wet = (struct nvt_uke_wet_state){};
}

void nvt_uke_matrix_set_wet_filter(struct nvt_uke_matrix *m, bool enabled)
{
	if (m->wet_filter_enabled == enabled)
		return;
	m->wet_filter_enabled = enabled;
	m->wet = (struct nvt_uke_wet_state){};
}

static unsigned int nvt_wet_drops(const s32 *delta, unsigned int node)
{
	const unsigned int row = node / NVT_UKE_COLUMNS;
	const unsigned int column = node % NVT_UKE_COLUMNS;
	const s32 value = delta[node];
	unsigned int drops = 0;

	if (column && value - delta[node - 1] > NVT_WET_NEIGHBOR_DROP)
		drops++;
	if (column + 1 < NVT_UKE_COLUMNS &&
	    value - delta[node + 1] > NVT_WET_NEIGHBOR_DROP)
		drops++;
	if (row && value - delta[node - NVT_UKE_COLUMNS] > NVT_WET_NEIGHBOR_DROP)
		drops++;
	if (row + 1 < NVT_UKE_ROWS &&
	    value - delta[node + NVT_UKE_COLUMNS] > NVT_WET_NEIGHBOR_DROP)
		drops++;
	return drops;
}

static bool nvt_wet_dense(const s32 *delta)
{
	unsigned int node, drops = 0;

	for (node = 0; node < NVT_UKE_NODES; node++) {
		if (delta[node] < NVT_WET_NODE_FLOOR)
			continue;
		drops += nvt_wet_drops(delta, node);
		if (drops > NVT_WET_DENSE_EDGES)
			return true;
	}
	return false;
}

static bool nvt_wet_update(struct nvt_uke_matrix *m, u16 counter, s32 top)
{
	struct nvt_uke_wet_state *wet = &m->wet;

	if (wet->counter_valid && wet->counter == counter)
		return wet->dense_frames || wet->hold_frames;
	if (!wet->counter_valid || (u16)(wet->counter + 1) != counter)
		wet->dense_frames = 0;
	wet->counter = counter;
	wet->counter_valid = true;

	if (top >= NVT_WET_NODE_FLOOR && nvt_wet_dense(m->delta)) {
		if (wet->dense_frames < NVT_WET_CONFIRM_FRAMES)
			wet->dense_frames++;
	} else {
		wet->dense_frames = 0;
	}

	if (wet->dense_frames == NVT_WET_CONFIRM_FRAMES)
		wet->hold_frames = NVT_WET_HOLD_FRAMES;
	else if (wet->hold_frames)
		wet->hold_frames--;
	return wet->dense_frames || wet->hold_frames;
}

static unsigned int nvt_root(struct nvt_uke_matrix *m, unsigned int node)
{
	unsigned int root = node, next;

	while (m->parent[root] != root)
		root = m->parent[root];
	while (m->parent[node] != node) {
		next = m->parent[node];
		m->parent[node] = (u16)root;
		node = next;
	}
	return root;
}

static u16 nvt_axis(u64 weighted, u32 weight, const u32 *map,
		    unsigned int count, u16 maximum)
{
	u32 value = (u32)(weighted / weight);

	/* Extend only the outer intervals; preserve calibrated interior coordinates. */
	if (value <= map[0])
		return 0;
	if (value >= map[count - 1])
		return maximum;
	if (value < map[1])
		return (u16)(((u64)(value - map[0]) * map[1]) /
			     (map[1] - map[0]));
	if (value > map[count - 2])
		return (u16)(map[count - 2] +
			((u64)(value - map[count - 2]) * (maximum - map[count - 2])) /
			(map[count - 1] - map[count - 2]));
	return (u16)value;
}

int nvt_uke_matrix_process(struct nvt_uke_matrix *m,
	const struct nvt_uke_frame *frame, u16 max_x, u16 max_y,
	struct nvt_uke_contacts *contacts)
{
	struct {
		u64 x, y;
		u32 weight;
		unsigned int root, nodes;
	} blobs[NVT_UKE_CONTACTS] = { 0 };
	unsigned int node, other, root, count = 0, output = 0, i;
	int dx, dy, row, column, next_row, next_column, top = 0;
	s32 value, best;
	bool reject_impulses = false;
#ifdef CONFIG_RUST
	bool filtered = false;
#endif
	u16 skip = 0;

	if (!m || !frame || !frame->matrix_le || !contacts || !max_x || !max_y ||
	    (frame->scan_mode != 2 && frame->scan_mode != 4))
		return -EINVAL;
	memset(contacts, 0, sizeof(*contacts));
	for (node = 0; node < NVT_UKE_COLUMNS; node++)
		if (m->columns[node] > max_x ||
		    (node && m->columns[node] <= m->columns[node - 1]))
			return -EINVAL;
	for (node = 0; node < NVT_UKE_ROWS; node++)
		if (m->rows[node] > max_y ||
		    (node && m->rows[node] <= m->rows[node - 1]))
			return -EINVAL;
	if (m->samples < NVT_UKE_CALIBRATION_FRAMES) {
		for (node = 0; node < NVT_UKE_NODES; node++)
			m->reference[node] += (s16)get_unaligned_le16(frame->matrix_le + node * 2);
		m->samples++;
		/* The sum of 32 frames is the baseline in Q5 units. */
		return 0;
	}
	for (node = 0; node < NVT_UKE_NODES; node++) {
		value = (s16)get_unaligned_le16(frame->matrix_le + node * 2);
		m->delta[node] = value - m->reference[node] / 32;
		if (m->delta[node] > top)
			top = m->delta[node];
	}
	if (m->wet_filter_enabled)
		reject_impulses = nvt_wet_update(m, frame->counter, top);

	/* Below the minimum peak no ascent can produce a contact. Keep
	 * the wet state and quiet baseline updates, but skip scratch writes.
	 */
	if (top < NVT_UKE_PEAK_UP)
		goto update_reference;
	memset(m->parent, 0xff, sizeof(m->parent));

#ifdef CONFIG_RUST
collect_peaks:
#endif
	for (node = 0; node < NVT_UKE_NODES; node++) {
		bool suppressed = false;

		if (m->delta[node] < NVT_NOISE)
			continue;
		row = (int)(node / NVT_UKE_COLUMNS);
		column = (int)(node % NVT_UKE_COLUMNS);
		root = node;
		best = m->delta[node];
		for (dy = -1; dy <= 1; dy++) {
			next_row = row + dy;
			if (next_row < 0 || next_row >= NVT_UKE_ROWS)
				continue;
			for (dx = -1; dx <= 1; dx++) {
				next_column = column + dx;
				if (next_column < 0 || next_column >= NVT_UKE_COLUMNS)
					continue;
				other = (unsigned int)(next_row * NVT_UKE_COLUMNS + next_column);
				if (m->delta[other] > best ||
				    (m->delta[other] == best && other < root)) {
					root = other;
					best = m->delta[other];
				}
			}
		}
#ifdef CONFIG_RUST
		/* Consume the overflow mask before rebuilding this ascent link. */
		suppressed = filtered && m->parent[node];
#endif
		m->parent[node] = (u16)root;
		if (root == node && best >= NVT_UKE_PEAK_UP && !suppressed) {
			/* Discard isolated impulses before they can consume blob slots. */
			if (reject_impulses && best >= NVT_WET_NODE_FLOOR &&
			    nvt_wet_drops(m->delta, node) == 4)
				continue;
			if (count == NVT_UKE_CONTACTS) {
#ifdef CONFIG_RUST
				/* A multi-peak palm can exhaust the slots before the
				 * normal edge pass. Recollect once, before weighting.
				 * Do not advance wet state or sample the sensor again.
				 */
				if (m->edge_palm_filter && !filtered &&
				    nvt_uke_edge_retry(m->delta, m->parent, NVT_UKE_NODES,
						       NVT_UKE_PEAK_UP, NVT_MAX_BLOB_NODES)) {
					filtered = true;
					count = 0;
					goto collect_peaks;
				}
#endif
				/* Never truncate an overfull set of remaining peaks. */
				m->quiet = 0;
				return 0;
			}
			blobs[count++].root = root;
		}
	}
	for (node = 0; node < NVT_UKE_NODES; node++) {
		if (m->parent[node] == NVT_NO_PARENT)
			continue;
		root = nvt_root(m, node);
		for (i = 0; i < count; i++) {
			if (blobs[i].root != root)
				continue;
			value = m->delta[node] - NVT_NOISE + 1;
			blobs[i].nodes++;
			blobs[i].weight += (u32)value;
			blobs[i].x += (u64)value * m->columns[node % NVT_UKE_COLUMNS];
			blobs[i].y += (u64)value * m->rows[node / NVT_UKE_COLUMNS];
			break;
		}
	}
#ifdef CONFIG_RUST
	/* All weighted sums are complete. The next scan resets parent[]. */
	if (m->edge_palm_filter && !filtered && count > 1) {
		u16 peaks[NVT_UKE_CONTACTS];

		for (i = 0; i < count; i++)
			peaks[i] = blobs[i].root;
		skip = nvt_uke_edge_mask(m->delta, m->parent, NVT_UKE_NODES,
					 peaks, count, NVT_UKE_PEAK_UP, NVT_MAX_BLOB_NODES);
	}
#endif
	for (i = 0; i < count; i++) {
		if ((skip & (1U << i)) || blobs[i].nodes < 2 ||
		    blobs[i].nodes > NVT_MAX_BLOB_NODES)
			continue;
		contacts->x[output] = nvt_axis(blobs[i].x, blobs[i].weight,
			m->columns, NVT_UKE_COLUMNS, max_x);
		contacts->y[output] = nvt_axis(blobs[i].y, blobs[i].weight,
			m->rows, NVT_UKE_ROWS, max_y);
		contacts->peak[output] = (u16)m->delta[blobs[i].root];
		contacts->active |= (u16)(1U << output++);
	}

update_reference:
	/* Adapt only after a sustained quiet interval; held fingers keep their baseline. */
	if (top < NVT_UKE_PEAK_UP) {
		if (m->quiet < 64)
			m->quiet++;
		if (m->quiet == 64)
			for (node = 0; node < NVT_UKE_NODES; node++) {
				value = (s16)get_unaligned_le16(frame->matrix_le + node * 2);
				m->reference[node] += (value * 32 - m->reference[node]) / 64;
			}
	} else {
		m->quiet = 0;
	}
	return 0;
}
