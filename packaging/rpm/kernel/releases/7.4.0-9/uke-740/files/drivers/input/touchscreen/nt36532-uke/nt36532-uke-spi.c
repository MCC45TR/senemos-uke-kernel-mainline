// SPDX-License-Identifier: GPL-2.0-or-later
/* Uke native multitouch input.
 * Uke firmware, SPI, panel lifetime and gesture contracts remain board-specific.
 */
#include <crypto/sha2.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/irq.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/pm_wakeup.h>
#include <linux/property.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/string.h>
#include <linux/uke-o82-touch.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include <drm/drm_panel.h>

#include "nt36532-uke-protocol.h"
#include "nt36532-uke-matrix.h"

#define CREATE_TRACE_POINTS
#include <trace/events/uke_touch.h>
#undef CREATE_TRACE_POINTS

#define NVT_UKE_WIRE_SIZE (NVT_UKE_FRAME_SIZE + 2)
#define NVT_UKE_IRQ_FALLBACK_MS 50
#define NVT_UKE_STALE_INPUT_MS 100
#define NVT_UKE_POLL_PERIOD_MS 20

struct nvt_uke_pen {
	u16 counter, x, y, present, touch;
};

#ifdef CONFIG_RUST
static bool focus_pen_scan;
module_param(focus_pen_scan, bool, 0400);
MODULE_PARM_DESC(focus_pen_scan, "Arm CSOT M80P scans on fresh Bluetooth pressure");
static bool focus_pen;
module_param(focus_pen, bool, 0400);
MODULE_PARM_DESC(focus_pen, "Receive CSOT M80P stylus scans without changing controller mode");
extern bool nvt_uke_pen_decode(const u8 *p, size_t size, const u32 *columns,
			       const u32 *rows, struct nvt_uke_pen *out);
#else
#define focus_pen_scan false
#define focus_pen false
#define nvt_uke_pen_decode(...) false
#endif

static bool game_mode;
module_param(game_mode, bool, 0400);
MODULE_PARM_DESC(game_mode, "Request and verify OEM game mode after THP firmware initialization");

static bool responsive_motion;
module_param(responsive_motion, bool, 0644);
MODULE_PARM_DESC(responsive_motion, "Reduce position lag during an established single-finger drag");

struct nvt_uke_touch {
	struct spi_device *spi;
	struct input_dev *wake_input;
	struct input_dev *pen_input;
	struct input_handler pressure_handler, button_handler;
	struct device *pressure_parent;
	struct input_handle *button_owner;
	bool pen_in_range, button_pending;
	u64 button_at;
	spinlock_t pressure_lock;
	unsigned int pressure_sources;
	u64 pressure_at;
	u16 pressure;
	u16 pen_counter;
	bool pen_active, pen_counter_valid;
	bool bark_muted;
	bool pen_scanning, pen_scan_blocked;
	struct touchscreen_properties prop;
	struct drm_panel_follower follower;
	struct notifier_block panel_notifier;
	struct notifier_block supply_notifier;
	const struct firmware *firmware;
	struct nvt_uke_io io;
	struct work_struct boot_work;
	struct work_struct charger_work;
	struct delayed_work poll_work;
	struct nvt_uke_matrix matrix;
	/* ctrl changes state; workers never acquire it or a panel lock. */
	struct mutex ctrl, io_lock, irq_lock;
	spinlock_t state_lock;
	u64 epoch, transfer_epoch, panel_state;
	bool panel_ready, suspended, removed, fault;
	bool irq_enabled, booted, idle_reset;
	bool gesture_io, gesture_armed, irq_wake, gesture_pending;
	bool firmware_ready;
	bool charger_known, charger_online;
	bool game_requested, game_known, game_configured;
	unsigned int watchdog;
	u64 input_packets, input_errors;
	u64 io_errors, recovery_attempts;
	u64 checksum_retries, checksum_recovered, checksum_second_reads;
	unsigned int recovery_budget;
	unsigned long last_irq, last_valid, last_progress;
	u16 frame_counter;
	bool frame_counter_valid;
	u16 contacts_active;
	u64 last_matrix_ns;
	u16 candidate_counter;
	u8 candidate_count;
	bool candidate_valid;
	struct input_mt_pos motion_center, motion_raw;
	int motion_x_direction, motion_y_direction;
	u8 motion_slot;
	bool motion_valid;
	u8 *tx, *rx, *frame;
	struct spi_message page_msg, scan_msg;
	struct spi_transfer page_xfer, scan_xfer;
};

static bool nvt_active(struct nvt_uke_touch *t)
{
	return t->panel_ready && !t->suspended &&
		!t->removed && !t->fault;
}

static void nvt_schedule_poll(struct nvt_uke_touch *t)
{
	unsigned long quiet = msecs_to_jiffies(NVT_UKE_IRQ_FALLBACK_MS);
	unsigned long age = jiffies - t->last_irq;
	unsigned long delay = msecs_to_jiffies(NVT_UKE_POLL_PERIOD_MS);
	unsigned long flags;

	if (age < quiet)
		delay = quiet - age;
	/* Fence requeue against the state invalidation before quiesce/remove. */
	spin_lock_irqsave(&t->state_lock, flags);
	if (nvt_active(t) && t->booted && !t->gesture_armed &&
	    t->transfer_epoch == t->epoch)
		mod_delayed_work(system_long_wq, &t->poll_work, delay);
	spin_unlock_irqrestore(&t->state_lock, flags);
}

/* A pressure report cannot assert proximity or tip contact. */
static void nvt_pressure_event(struct input_handle *handle, unsigned int type,
			       unsigned int code, int value)
{
	struct nvt_uke_touch *t = handle->handler->private;
	unsigned long flags;

	/* MSC_RAW includes consecutive identical reports. ABS zero also
	 * covers a malformed report or the HID driver's suspend path.
	 */
	if (!(type == EV_MSC && code == MSC_RAW) &&
	    !(type == EV_ABS && code == ABS_PRESSURE && !value))
		return;

	spin_lock_irqsave(&t->pressure_lock, flags);
	if (t->pressure_sources == 1 && value > 0 && value <= 8191) {
		/* Restore button pairing after competing sources leave. */
		t->pressure_parent = handle->dev->dev.parent;
		t->pressure = value;
		t->pressure_at = ktime_get_boottime_ns();
	} else {
		t->pressure = 0;
	}
	spin_unlock_irqrestore(&t->pressure_lock, flags);
}

static void nvt_pressure_source(struct nvt_uke_touch *t, bool connected,
				struct device *parent)
{
	unsigned long flags;

	spin_lock_irqsave(&t->pressure_lock, flags);
	if (connected)
		t->pressure_sources++;
	else
		t->pressure_sources--;
	t->pressure_parent = connected && t->pressure_sources == 1 ? parent : NULL;
	t->pen_in_range = false;
	t->button_owner = NULL;
	t->button_pending = false;
	t->pressure_at = 0;
	t->pressure = 0;
	spin_unlock_irqrestore(&t->pressure_lock, flags);
}

static int nvt_pressure_sample(struct nvt_uke_touch *t, bool contact, u64 scan)
{
	unsigned long flags;
	int pressure = 0;

	/* At most one observed 30 Hz reporting period. No extrapolation. */
	spin_lock_irqsave(&t->pressure_lock, flags);
	if (!contact)
		t->pressure = 0;
	else if (t->pressure_sources == 1 && scan >= t->pressure_at &&
		 scan - t->pressure_at <= NSEC_PER_SEC / 30)
		pressure = t->pressure;
	spin_unlock_irqrestore(&t->pressure_lock, flags);
	return pressure;
}

/* Only the small M80P button changes role. Keep Page Up and Page Down
 * on the original keyboard. A consumed press owns its repeat and release
 * even if the tool leaves range first. Never call input_report_* while
 * the keyboard's event lock is held.
 */
static bool nvt_button_filter(struct input_handle *h, unsigned int type,
			      unsigned int code, int value)
{
	struct nvt_uke_touch *t = h->handler->private;
	unsigned long flags;
	bool consume;

	if (type != EV_KEY || code != KEY_F19)
		return false;

	spin_lock_irqsave(&t->pressure_lock, flags);
	consume = !!h->private;
	if (value == 1 && !consume && t->pen_in_range && t->pressure_sources == 1 &&
	    t->pressure_parent && h->dev->dev.parent == t->pressure_parent &&
	    !t->button_owner) {
		h->private = t;
		t->button_owner = h;
		t->button_at = ktime_get_boottime_ns();
		t->button_pending = true;
		consume = true;
	} else if (!value && consume) {
		h->private = NULL;
		if (t->button_owner == h)
			t->button_owner = NULL;
	}
	spin_unlock_irqrestore(&t->pressure_lock, flags);
	return consume;
}

static void nvt_pen_button(struct nvt_uke_touch *t, bool in_range)
{
	unsigned long flags;
	bool down, tap;

	spin_lock_irqsave(&t->pressure_lock, flags);
	t->pen_in_range = in_range;
	if (!in_range || t->pressure_sources != 1 ||
	    ktime_get_boottime_ns() - t->button_at >= 15ULL * NSEC_PER_SEC) {
		t->button_owner = NULL;
		t->button_pending = false;
	}
	down = !!t->button_owner;
	tap = t->button_pending && !down;
	t->button_pending = false;
	spin_unlock_irqrestore(&t->pressure_lock, flags);

	/* Preserve a complete tap that fit between two matrix scans. */
	if (tap) {
		input_report_key(t->pen_input, BTN_STYLUS, 1);
		input_sync(t->pen_input);
	}
	input_report_key(t->pen_input, BTN_STYLUS, down);
}

static void nvt_release_pen(struct nvt_uke_touch *t)
{
	if (t->pen_active) {
		input_report_key(t->pen_input, BTN_TOUCH, 0);
		nvt_pen_button(t, false);
		input_report_abs(t->pen_input, ABS_PRESSURE, 0);
		nvt_pressure_sample(t, false, 0);
		input_report_key(t->pen_input, BTN_TOOL_PEN, 0);
		input_sync(t->pen_input);
		t->pen_active = false;
	}
}

/* A fresh, positive M80P sample starts a session. Hold across short lifts,
 * but never reuse a sample to report tip contact or wake a sleeping panel.
 */
static bool nvt_scan_requested(struct nvt_uke_touch *t, bool starting)
{
	unsigned long flags;
	bool requested;
	u64 now;

	spin_lock_irqsave(&t->pressure_lock, flags);
	now = ktime_get_boottime_ns();
	requested = t->pressure_sources == 1 && t->pressure_at &&
		    now >= t->pressure_at && now - t->pressure_at <
		    (starting ? NSEC_PER_SEC / 30 : 2ULL * NSEC_PER_SEC) &&
		    (!starting || t->pressure);
	spin_unlock_irqrestore(&t->pressure_lock, flags);
	return requested;
}

static int nvt_stop_pen_scan(struct nvt_uke_touch *t)
{
	bool attempted;
	int ret;

	if (!t->pen_scanning)
		return 0;
	nvt_release_pen(t);
	ret = nvt_uke_pen_scan(&t->io, false, &attempted);
	if (!ret)
		t->pen_scanning = false;
	return ret;
}

static void nvt_release_contacts(struct nvt_uke_touch *t)
{
	unsigned int i;

	nvt_release_pen(t);
	t->pen_counter_valid = false;
	if (!t->wake_input)
		return;
	for (i = 0; i < NVT_UKE_CONTACTS; i++) {
		input_mt_slot(t->wake_input, i);
		input_mt_report_slot_state(t->wake_input, MT_TOOL_FINGER, false);
	}
	input_mt_sync_frame(t->wake_input);
	input_sync(t->wake_input);
	t->contacts_active = 0;
	t->candidate_valid = false;
	t->motion_valid = false;
}

static int nvt_stable_axis(int value, int center, int margin, int maximum)
{
	if (!value || value == maximum)
		return value;
	if (value > center + margin)
		return value - margin;
	if (value < center - margin)
		return value + margin;
	return center;
}

static int nvt_tracking_axis(int value, int previous, int center, int margin,
			     int maximum, bool responsive, int *tracking)
{
	int stable = nvt_stable_axis(value, center, margin, maximum);
	int step = value - previous;
	int direction = (step > 0) - (step < 0);
	int target, limit;

	if (!responsive || !direction || !value || value == maximum ||
	    (direction > 0 ? value <= center : value >= center)) {
		*tracking = 0;
		return stable;
	}

	if (*tracking != direction) {
		*tracking = 0;
		if (stable == center ||
		    (direction > 0 ? previous <= center : previous >= center))
			return stable;
		*tracking = direction;
	}

	/* Bound additional motion per scan once the usual deadband is crossed. */
	target = nvt_stable_axis(value, center, margin / 2, maximum);
	limit = center + 2 * step;
	if (direction > 0)
		return min(target, max(stable, limit));
	return max(target, min(stable, limit));
}

static void nvt_order_new_slots(const struct input_mt_pos *positions, int *slots,
		unsigned int count, u16 previous, u16 starting)
{
	unsigned int i, j, selected, lowest, best, score, distance;
	u16 remaining = 0, visited = 0;
	int saved;

	if (count < 3)
		return;
	for (i = 0; i < count; i++) {
		if (previous & (1U << slots[i]))
			visited |= (u16)(1U << i);
		else if (starting & (1U << i))
			remaining |= (u16)(1U << i);
	}
	/* Slot-ordered consumers must see a coherent group without moving held IDs. */
	while (remaining) {
		selected = lowest = count;
		best = ~0U;
		for (i = 0; i < count; i++) {
			if (!(remaining & (1U << i)))
				continue;
			if (lowest == count || slots[i] < slots[lowest])
				lowest = i;
			score = visited ? ~0U : 0;
			for (j = 0; j < count; j++) {
				if (!((visited ? visited : remaining) & (1U << j)))
					continue;
				distance = (unsigned int)(abs(positions[i].x - positions[j].x) +
					abs(positions[i].y - positions[j].y));
				if (!visited)
					score += distance;
				else if (distance < score)
					score = distance;
			}
			if (selected == count || score < best) {
				selected = i;
				best = score;
			}
		}
		saved = slots[selected];
		slots[selected] = slots[lowest];
		slots[lowest] = saved;
		visited |= (u16)(1U << selected);
		remaining &= (u16)~(1U << selected);
	}
}

/* Overlap two nominal 3x3 peak neighborhoods. For a faster swipe,
 * require a second large step in the same direction instead.
 */
static bool nvt_start_axis(int now, int last, int older, int span)
{
	int step = now - last;

	if (abs(step) <= span)
		return true;
	return step > 0 ? last - older > span : older - last > span;
}

static void nvt_publish_contacts(struct nvt_uke_touch *t,
		const struct nvt_uke_frame *frame, int frame_error, u64 begin_ns)
{
	struct nvt_uke_contacts contacts;
	struct input_mt_pos motion_raw = {};
	struct input_mt_pos positions[NVT_UKE_CONTACTS];
	int slots[NVT_UKE_CONTACTS];
	unsigned int i, count = 0;
	bool confirmed;
	u64 now, last = t->last_matrix_ns;
	u16 starting = 0, previous = t->contacts_active;
	int ret = frame_error;

	if (!ret)
		ret = nvt_uke_matrix_process(&t->matrix, frame,
					    t->prop.max_x, t->prop.max_y, &contacts);
	if (ret) {
		t->candidate_valid = false;
		t->motion_x_direction = t->motion_y_direction = 0;
		t->input_errors++;
		if (time_after(jiffies, t->last_valid + msecs_to_jiffies(NVT_UKE_STALE_INPUT_MS)))
			nvt_release_contacts(t);
		dev_warn_ratelimited(&t->spi->dev, "Touch matrix packet rejected: %d\n", ret);
		return;
	}
	t->last_valid = jiffies;
	now = ktime_get_ns();
	t->last_matrix_ns = now;
	for (i = 0; i < NVT_UKE_CONTACTS; i++) {
		if (!(contacts.active & (1U << i)))
			continue;
		if (contacts.peak[i] >= NVT_UKE_PEAK_DOWN)
			starting |= (u16)(1U << count);
		touchscreen_set_mt_pos(&positions[count++], &t->prop, contacts.x[i], contacts.y[i]);
	}
	/* A firmware restart also needs 32 independent scans before a
	 * first contact can reach the compositor. Use only intervals
	 * within this calibration. Stop on the last sample, even if
	 * the panel stays slow. The panel worker requires active VRR.
	 */
	if (!previous && last && now > last &&
	    now - last > DIV_ROUND_UP_ULL(NSEC_PER_SEC, 144) &&
	    ((t->matrix.samples > 1 &&
	      t->matrix.samples < NVT_UKE_CALIBRATION_FRAMES) ||
	     (!t->candidate_valid && starting)))
		uke_o82_touch_frame(t->follower.panel, now, now - last);
	/* Confirm additions in two distinct sensor frames; held motion and lifts stay immediate. */
	confirmed = t->candidate_valid && t->candidate_counter != frame->counter &&
		t->candidate_count == count;
	if (!t->candidate_valid || t->candidate_counter != frame->counter) {
		/* Until the first slot is live, reuse the idle tracking pair
		 * as the last two candidates. A jump restarts confirmation
		 * at the new point. Never gate held fingers or multi-touch.
		 */
		if (!previous && count == 1) {
			struct input_mt_pos last = confirmed ? t->motion_raw : positions[0];

			if (confirmed)
				confirmed = nvt_start_axis(positions[0].x, last.x,
						t->motion_center.x, 2 * t->prop.max_x / NVT_UKE_COLUMNS) &&
					nvt_start_axis(positions[0].y, last.y,
						t->motion_center.y, 2 * t->prop.max_y / NVT_UKE_ROWS);
			t->motion_center = last;
			t->motion_raw = positions[0];
		}
		t->candidate_counter = frame->counter;
		t->candidate_count = (u8)count;
		/* An empty scan cannot be a pending finger. */
		t->candidate_valid = count != 0;
	}
	if (!confirmed)
		starting = 0;
	/* Empty or unconfirmed scans with no held slots cannot emit a change.
	 * Keep calibration, confirmation and the pen admission counter moving.
	 */
	if (!previous && !starting) {
		t->motion_valid = false;
		t->motion_x_direction = t->motion_y_direction = 0;
		t->input_packets++;
		return;
	}

	/* With unlimited matching distance, one tracked finger and one point
	 * have exactly one assignment. Keep its slot even after a multi-touch
	 * gesture left a nonzero slot active. Lifts must still sync the frame.
	 */
	if (count == 1 && t->motion_valid && t->motion_slot < NVT_UKE_CONTACTS &&
	    previous == (1U << t->motion_slot)) {
		slots[0] = t->motion_slot;
	} else {
		ret = input_mt_assign_slots(t->wake_input, slots, positions, count, 0);
		if (ret) {
			t->input_errors++;
			nvt_release_contacts(t);
			return;
		}
	}
	for (i = 0; i < count; i++) {
		if (slots[i] < 0 || slots[i] >= NVT_UKE_CONTACTS) {
			/* A full old frame can leave no free slot for a distant new contact. */
			nvt_release_contacts(t);
			return;
		}
	}
	nvt_order_new_slots(positions, slots, count, previous, starting);
	if (count == 1)
		motion_raw = positions[0];
	/* Suppress single-finger contact-patch roll, without filtering fresh presses. */
	if (count == 1 && t->motion_valid && t->motion_slot == slots[0] &&
	    (previous & (1U << slots[0]))) {
		bool responsive = READ_ONCE(responsive_motion);

		positions[0].x = nvt_tracking_axis(motion_raw.x, t->motion_raw.x,
			t->motion_center.x, t->prop.max_x / (2 * NVT_UKE_COLUMNS),
			t->prop.max_x, responsive, &t->motion_x_direction);
		positions[0].y = nvt_tracking_axis(motion_raw.y, t->motion_raw.y,
			t->motion_center.y, t->prop.max_y / (2 * NVT_UKE_ROWS),
			t->prop.max_y, responsive, &t->motion_y_direction);
	} else {
		t->motion_x_direction = t->motion_y_direction = 0;
	}
	t->contacts_active = 0;
	for (i = 0; i < count; i++) {
		/* A held finger may weaken without becoming a new touch on every frame. */
		if (!(starting & (1U << i)) && !(previous & (1U << slots[i])))
			continue;
		input_mt_slot(t->wake_input, (unsigned int)slots[i]);
		input_mt_report_slot_state(t->wake_input, MT_TOOL_FINGER, true);
		input_report_abs(t->wake_input, ABS_MT_POSITION_X, positions[i].x);
		input_report_abs(t->wake_input, ABS_MT_POSITION_Y, positions[i].y);
		t->contacts_active |= (u16)(1U << slots[i]);
	}
	t->motion_valid = count == 1 && t->contacts_active;
	if (t->motion_valid) {
		t->motion_center = positions[0];
		t->motion_raw = motion_raw;
		t->motion_slot = (u8)slots[0];
	}
	input_mt_sync_frame(t->wake_input);
	input_sync(t->wake_input);
	if (begin_ns)
		trace_uke_touch_scan(begin_ns, ktime_get_ns());
	t->input_packets++;
}

static int nvt_ready(void *context)
{
	struct nvt_uke_touch *t = context;
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&t->state_lock, flags);
	ret = (nvt_active(t) || (t->gesture_io && !t->suspended &&
		!t->removed && !t->fault)) && t->transfer_epoch == t->epoch ? 0 : -ESHUTDOWN;
	spin_unlock_irqrestore(&t->state_lock, flags);
	return ret;
}

/* io_lock owns the page, buffers and transfer_epoch for the entire operation. */
static int nvt_sync(struct nvt_uke_touch *t, struct spi_message *msg, size_t size)
{
	int ret = nvt_ready(t);

	if (ret)
		return ret;
	ret = spi_sync(t->spi, msg);
	if (ret)
		return ret;
	if (msg->actual_length != size)
		return -EIO;
	return nvt_ready(t);
}

static int nvt_prepare_scan(struct nvt_uke_touch *t)
{
	struct device *dev = &t->spi->dev;
	int ret;

	/* Keep the two CS boundaries and the epoch check between messages. */
	t->page_xfer.tx_buf = t->tx;
	t->page_xfer.len = 3;
	t->page_xfer.speed_hz = 1000000;
	t->page_xfer.bits_per_word = 8;
	spi_message_init_with_transfers(&t->page_msg, &t->page_xfer, 1);
	ret = devm_spi_optimize_message(dev, t->spi, &t->page_msg);
	if (ret)
		return ret;

	/* A page-aligned scan starts with a zero read command and zero fill. */
	t->scan_xfer.tx_buf = devm_kzalloc(dev, NVT_UKE_WIRE_SIZE, GFP_KERNEL);
	if (!t->scan_xfer.tx_buf)
		return -ENOMEM;
	t->scan_xfer.rx_buf = t->rx;
	t->scan_xfer.len = NVT_UKE_WIRE_SIZE;
	t->scan_xfer.speed_hz = 19200000;
	t->scan_xfer.bits_per_word = 8;
	spi_message_init_with_transfers(&t->scan_msg, &t->scan_xfer, 1);
	return devm_spi_optimize_message(dev, t->spi, &t->scan_msg);
}

static int nvt_transfer(struct nvt_uke_touch *t, size_t size, bool receive, bool fast)
{
	struct spi_transfer xfer = {
		.tx_buf = t->tx, .rx_buf = receive ? t->rx : NULL,
		.len = size, .speed_hz = fast ? 19200000 : 1000000,
		.bits_per_word = 8,
	};
	struct spi_message message;

	spi_message_init_with_transfers(&message, &xfer, 1);
	return nvt_sync(t, &message, size);
}

static int nvt_spi_io(struct nvt_uke_touch *t, u32 address, void *data,
		      size_t size, bool read, bool fast)
{
	int ret;

	if (!data || !size || size > NVT_UKE_FRAME_SIZE ||
	    address > 0xffffff || size - 1 > 0xffffff - address)
		return -EINVAL;
	t->tx[0] = 0xff;
	t->tx[1] = address >> 15;
	t->tx[2] = address >> 7;
	ret = nvt_sync(t, &t->page_msg, 3);
	if (ret)
		return ret;
	if (read && fast && data == t->frame && size == NVT_UKE_FRAME_SIZE &&
	    !(address & 0x7f))
		return nvt_sync(t, &t->scan_msg, NVT_UKE_WIRE_SIZE);

	memset(t->tx, 0, size + 2);
	t->tx[0] = (address & 0x7f) | (read ? 0 : 0x80);
	if (!read)
		memcpy(t->tx + 1, data, size);
	ret = nvt_transfer(t, size + (read ? 2 : 1), read, fast);
	if (!ret && read && data != t->rx + 2)
		memcpy(data, t->rx + 2, size);
	return ret;
}

static int nvt_read(void *context, u32 address, void *data, size_t size, bool fast)
{
	return nvt_spi_io(context, address, data, size, true, fast);
}

static int nvt_write(void *context, u32 address, const void *data, size_t size, bool fast)
{
	return nvt_spi_io(context, address, (void *)data, size, false, fast);
}

static void nvt_delay(void *context, unsigned int milliseconds)
{
	fsleep((unsigned long)milliseconds * USEC_PER_MSEC);
}

static int nvt_sha256(void *context, const u8 *data, size_t size, u8 digest[32])
{
	sha256(data, size, digest);
	return 0;
}

static void nvt_irq_set(struct nvt_uke_touch *t, bool enabled)
{
	unsigned long flags;
	bool active;

	mutex_lock(&t->irq_lock);
	spin_lock_irqsave(&t->state_lock, flags);
	active = (nvt_active(t) || (t->gesture_armed && !t->removed && !t->fault)) &&
		t->transfer_epoch == t->epoch;
	spin_unlock_irqrestore(&t->state_lock, flags);
	enabled &= active;
	if (enabled != t->irq_enabled) {
		if (enabled)
			enable_irq(t->spi->irq);
		else
			disable_irq(t->spi->irq);
		t->irq_enabled = enabled;
	}
	mutex_unlock(&t->irq_lock);
}

static void nvt_quiesce(struct nvt_uke_touch *t)
{
	int ret;
	unsigned long flags;

	/* State was invalidated first. Drain IRQ before its last work enqueue. */
	nvt_irq_set(t, false);
	cancel_delayed_work_sync(&t->poll_work);
	if (t->irq_wake) {
		ret = disable_irq_wake(t->spi->irq);
		if (ret)
			dev_err(&t->spi->dev, "THP wake IRQ disarm failed: %d\n", ret);
		else
			t->irq_wake = false;
	}
	cancel_work_sync(&t->boot_work);
	cancel_work_sync(&t->charger_work);
	mutex_lock(&t->io_lock);
	nvt_release_contacts(t);
	t->booted = false;
	spin_lock_irqsave(&t->state_lock, flags);
	t->gesture_pending = false;
	t->gesture_armed = false;
	t->gesture_io = false;
	t->recovery_budget = 0;
	t->pen_scan_blocked = false;
	spin_unlock_irqrestore(&t->state_lock, flags);
	t->watchdog = 0;
	t->idle_reset = false;
	mutex_unlock(&t->io_lock);
}

static void nvt_fault(struct nvt_uke_touch *t)
{
	unsigned long flags;

	t->firmware_ready = false;
	spin_lock_irqsave(&t->state_lock, flags);
	t->fault = true;
	t->epoch++;
	spin_unlock_irqrestore(&t->state_lock, flags);
	nvt_release_contacts(t);
}

static void nvt_apply_charger(struct nvt_uke_touch *t)
{
	struct power_supply *supply;
	union power_supply_propval value;
	int ret;

	if (!t->booted || nvt_ready(t))
		return;
	supply = power_supply_get_by_name("qcom-battmgr-usb");
	if (!supply)
		return;
	ret = power_supply_get_property(supply, POWER_SUPPLY_PROP_ONLINE, &value);
	power_supply_put(supply);
	if (ret || (value.intval != 0 && value.intval != 1))
		return;
	if (t->charger_known && t->charger_online == value.intval)
		return;
	/* The controller can accept the write before the readback fails. */
	t->charger_known = false;
	ret = nvt_uke_charger(&t->io, value.intval);
	if (!ret) {
		t->charger_online = value.intval;
		t->charger_known = true;
	} else if (ret != -ESHUTDOWN) {
		dev_warn_ratelimited(&t->spi->dev, "THP charger filter unavailable: %d\n", ret);
	}
}

static void nvt_charger_worker(struct work_struct *work)
{
	struct nvt_uke_touch *t = container_of(work, struct nvt_uke_touch, charger_work);

	mutex_lock(&t->io_lock);
	nvt_apply_charger(t);
	mutex_unlock(&t->io_lock);
}

static int nvt_supply_changed(struct notifier_block *nb, unsigned long event, void *data)
{
	struct nvt_uke_touch *t = container_of(nb, struct nvt_uke_touch, supply_notifier);
	struct power_supply *supply = data;

	if (event == PSY_EVENT_PROP_CHANGED &&
	    !strcmp(supply->desc->name, "qcom-battmgr-usb"))
		queue_work(system_long_wq, &t->charger_work);
	return NOTIFY_OK;
}

static void nvt_boot_worker(struct work_struct *work)
{
	struct nvt_uke_touch *t = container_of(work, struct nvt_uke_touch, boot_work);
	unsigned long flags;
	int ret;

	nvt_irq_set(t, false);
	mutex_lock(&t->io_lock);
	spin_lock_irqsave(&t->state_lock, flags);
	t->transfer_epoch = t->epoch;
	spin_unlock_irqrestore(&t->state_lock, flags);
	t->booted = false;
	t->firmware_ready = false;
	nvt_release_contacts(t);
	nvt_uke_matrix_reset(&t->matrix);
	t->frame_counter_valid = false;
	t->pen_scanning = false;
	if (t->pen_input) {
		spin_lock_irqsave(&t->pressure_lock, flags);
		t->pressure_at = 0;
		t->pressure = 0;
		spin_unlock_irqrestore(&t->pressure_lock, flags);
	}
	ret = nvt_ready(t);
	if (!ret)
		ret = nvt_uke_boot(&t->io, t->firmware->data, t->firmware->size,
				   t->idle_reset);
	if (!ret)
		ret = nvt_uke_coordinate_mode(&t->io, false);
	/* Preserve the firmware default until a mode was explicitly requested. */
	t->game_known = false;
	if (!ret && t->game_configured) {
		int game_ret = nvt_uke_game_mode(&t->io, t->game_requested);

		if (!game_ret)
			t->game_known = true;
		else if (game_ret == -ESHUTDOWN)
			ret = game_ret;
		else
			dev_warn_ratelimited(&t->spi->dev,
					     "THP game mode unavailable: %d\n", game_ret);
	}
	t->idle_reset = false;
	t->watchdog = 0;
	if (!ret) {
		t->booted = true;
		t->firmware_ready = true;
		t->charger_known = false;
		t->last_irq = t->last_valid = jiffies;
		nvt_apply_charger(t);
		nvt_schedule_poll(t);
	} else if (ret != -ESHUTDOWN) {
		nvt_fault(t);
		dev_err_ratelimited(&t->spi->dev, "THP firmware start failed: %d\n", ret);
	}
	mutex_unlock(&t->io_lock);
	if (!ret)
		nvt_irq_set(t, true);
}

/* A stylus scan replaces a finger scan. Never pass it to baseline learning. */
static bool nvt_handle_pen(struct nvt_uke_touch *t, int watchdog)
{
	struct nvt_uke_pen p;
	u64 scan;

	if (!t->pen_input)
		return false;
	if (watchdog > 0 || get_unaligned_le32(t->frame + 264) != 0x509) {
		nvt_release_pen(t);
		return false;
	}
	scan = ktime_get_boottime_ns();
	if (!nvt_uke_pen_decode(t->frame + 256, NVT_UKE_FRAME_SIZE - 256,
				t->matrix.columns, t->matrix.rows, &p)) {
		nvt_release_pen(t);
		return false;
	}
	/* A verified pen scan ends the finger stream even on detach. */
	if (t->contacts_active || t->candidate_valid)
		nvt_release_contacts(t);
	t->frame_counter_valid = false;
	if (focus_pen_scan && !focus_pen &&
	    (!t->pen_scanning || !nvt_scan_requested(t, false))) {
		nvt_release_pen(t);
		return true;
	}
	if (t->pen_counter_valid && t->pen_counter == p.counter) {
		if (time_after_eq(jiffies, t->last_progress +
				  msecs_to_jiffies(NVT_UKE_STALE_INPUT_MS)))
			nvt_release_pen(t);
		return true;
	}
	t->pen_counter = p.counter;
	t->pen_counter_valid = true;
	t->last_progress = jiffies;
	if (t->bark_muted)
		return true;
	if (!p.present) {
		nvt_pressure_sample(t, false, 0);
		nvt_release_pen(t);
		return true;
	}
	input_report_key(t->pen_input, BTN_TOUCH, p.touch);
	input_report_key(t->pen_input, BTN_TOOL_PEN, 1);
	input_report_abs(t->pen_input, ABS_PRESSURE, nvt_pressure_sample(t, p.touch, scan));
	touchscreen_report_pos(t->pen_input, &t->prop, p.x, p.y, false);
	nvt_pen_button(t, true);
	input_sync(t->pen_input);
	t->pen_active = true;
	return true;
}

static void nvt_read_contacts(struct nvt_uke_touch *t)
{
	struct nvt_uke_frame frame;
	u64 begin_ns;
	int ret, watchdog;
	unsigned int retry;
	unsigned long flags;
	bool duplicate, recovery = false;

	if (!t->booted || nvt_ready(t))
		return;
	begin_ns = trace_uke_touch_scan_enabled() ? ktime_get_ns() : 0;
	ret = nvt_uke_read_frame(&t->io, t->frame);
	if (ret)
		goto io_error;
	watchdog = nvt_uke_watchdog(t->frame, NVT_UKE_FRAME_SIZE, &t->watchdog);
	if (nvt_ready(t))
		return;
	if (nvt_handle_pen(t, watchdog))
		return;
	ret = nvt_uke_decode(t->frame, NVT_UKE_FRAME_SIZE, &frame);
	/* Retry only integrity failures. Never publish a damaged matrix. */
	for (retry = 0; retry < 2 && ret == -EILSEQ && watchdog <= 0; retry++) {
		if (nvt_ready(t))
			return;
		if (!retry)
			t->checksum_retries++;
		else
			t->checksum_second_reads++;
		ret = nvt_uke_read_frame(&t->io, t->frame);
		if (ret)
			goto io_error;
		if (nvt_ready(t))
			return;
		watchdog = nvt_uke_watchdog(t->frame, NVT_UKE_FRAME_SIZE, &t->watchdog);
		if (nvt_handle_pen(t, watchdog))
			return;
		ret = nvt_uke_decode(t->frame, NVT_UKE_FRAME_SIZE, &frame);
		if (!ret)
			t->checksum_recovered++;
	}
	duplicate = !ret && t->frame_counter_valid && t->frame_counter == frame.counter;
	if (!ret && !duplicate) {
		t->frame_counter = frame.counter;
		t->frame_counter_valid = true;
		t->last_progress = jiffies;
	}
	/* Several IRQs can read the same valid THP frame inside one scan period. */
	if (watchdog > 0 && (ret ||
	    time_after_eq(jiffies, t->last_progress + msecs_to_jiffies(NVT_UKE_STALE_INPUT_MS)))) {
		nvt_release_contacts(t);
		t->idle_reset = watchdog == 0xfe;
		t->booted = false;
		t->firmware_ready = false;
		queue_work(system_long_wq, &t->boot_work);
		return;
	}
	/* A frozen counter can outlive the contact without a watchdog marker. */
	if (duplicate && (t->contacts_active || t->candidate_valid) &&
	    time_after_eq(jiffies, t->last_progress + msecs_to_jiffies(NVT_UKE_STALE_INPUT_MS))) {
		if (t->contacts_active)
			nvt_release_contacts(t);
		else
			t->candidate_valid = false;
		return;
	}
	/* Advance the contact state and matrix calibration once per scan. */
	if (!duplicate && !t->bark_muted)
		nvt_publish_contacts(t, &frame, ret, begin_ns);
	return;

io_error:
	if (ret == -ESHUTDOWN)
		return;
	t->booted = false;
	t->io_errors++;
	nvt_fault(t);
	/* One verified cold reload per powered lifecycle, never a reset loop. */
	spin_lock_irqsave(&t->state_lock, flags);
	if (t->panel_ready && !t->suspended && !t->removed && t->recovery_budget) {
		t->recovery_budget = 0;
		t->fault = false;
		t->idle_reset = false;
		t->recovery_attempts++;
		recovery = true;
	}
	spin_unlock_irqrestore(&t->state_lock, flags);
	dev_warn_ratelimited(&t->spi->dev,
		"THP frame read failed: %d; bounded recovery=%u\n",
		ret, (unsigned int)recovery);
	/* The worker disables IRQ outside this threaded handler. */
	queue_work(system_long_wq, &t->boot_work);
}

/* Called only from the normal IRQ/poll path with io_lock held. */
static int nvt_sync_pen_scan(struct nvt_uke_touch *t)
{
	bool attempted;
	int ret;

	if (!focus_pen_scan || !t->pen_input || !t->booted ||
	    t->gesture_armed || nvt_ready(t))
		return 0;
	if (t->pen_scanning) {
		if (time_after_eq(jiffies, t->last_progress + msecs_to_jiffies(2000)))
			t->pen_scan_blocked = true;
		if (!t->pen_scan_blocked && nvt_scan_requested(t, false))
			return 0;
		return nvt_stop_pen_scan(t);
	}

	if (t->pen_scan_blocked || t->game_requested || t->contacts_active ||
	    t->candidate_valid || t->pen_active || !t->frame_counter_valid ||
	    !nvt_scan_requested(t, true))
		return 0;

	ret = nvt_uke_pen_scan(&t->io, true, &attempted);
	/* Even a failed write may have reached the device. */
	t->pen_scanning = attempted;
	if (ret) {
		t->pen_scan_blocked = true;
		if (ret == -ESHUTDOWN)
			return ret;
		dev_warn_ratelimited(&t->spi->dev, "Pen scan start failed: %d\n", ret);
		return nvt_stop_pen_scan(t);
	}
	/* The Bluetooth device may have left while SPI waited for an ACK. */
	if (!nvt_scan_requested(t, false))
		return nvt_stop_pen_scan(t);
	t->last_progress = jiffies;
	t->pen_counter_valid = false;
	return 0;
}

static void nvt_scan_contacts(struct nvt_uke_touch *t)
{
	u64 packets = t->input_packets;
	int ret;

	nvt_read_contacts(t);
	/* Do not initiate a mode change on an invalid or repeated scan. */
	if (t->input_packets == packets && !t->pen_scanning)
		return;
	ret = nvt_sync_pen_scan(t);
	if (ret && ret != -ESHUTDOWN) {
		/* A failed restore leaves the scan mode unknown. Reuse the normal
		 * firmware path once with automatic pen entry blocked until quiesce.
		 */
		t->pen_scan_blocked = true;
		t->booted = false;
		t->firmware_ready = false;
		nvt_release_contacts(t);
		dev_warn_ratelimited(&t->spi->dev, "Pen scan restore failed: %d\n", ret);
		queue_work(system_long_wq, &t->boot_work);
	}
}

static void nvt_poll_worker(struct work_struct *work)
{
	struct nvt_uke_touch *t = container_of(to_delayed_work(work), struct nvt_uke_touch, poll_work);

	mutex_lock(&t->io_lock);
	/* The normal idle interrupt period is about 33 ms on Uke. */
	if (!t->gesture_armed &&
	    jiffies - t->last_irq >= msecs_to_jiffies(NVT_UKE_IRQ_FALLBACK_MS))
		nvt_scan_contacts(t);
	nvt_schedule_poll(t);
	mutex_unlock(&t->io_lock);
}

/* Device IRQs may resume before SPI and the normal device resume callback.
 * Remember only that an interrupt arrived. Never replay an old frame.
 */
static void nvt_gesture_irq(struct nvt_uke_touch *t)
{
	unsigned long flags;
	bool suspended;

	lockdep_assert_held(&t->io_lock);
	if (!device_may_wakeup(&t->spi->dev))
		return;
	spin_lock_irqsave(&t->state_lock, flags);
	suspended = t->suspended;
	if (suspended && t->gesture_armed && t->gesture_io &&
	    !t->removed && !t->fault && t->transfer_epoch == t->epoch)
		t->gesture_pending = true;
	spin_unlock_irqrestore(&t->state_lock, flags);
	if (suspended || !t->gesture_armed || nvt_ready(t) ||
	    nvt_uke_read_frame(&t->io, t->frame) ||
	    nvt_uke_double_tap(t->frame, NVT_UKE_GESTURE_SIZE) != 1 ||
	    nvt_ready(t) || !device_may_wakeup(&t->spi->dev))
		return;

	pm_wakeup_event(&t->spi->dev, 500);
	input_report_key(t->wake_input, KEY_WAKEUP, 1);
	input_sync(t->wake_input);
	input_report_key(t->wake_input, KEY_WAKEUP, 0);
	input_sync(t->wake_input);
}

static irqreturn_t nvt_irq_thread(int irq, void *context)
{
	struct nvt_uke_touch *t = context;

	mutex_lock(&t->io_lock);
	t->last_irq = jiffies;
	if (t->gesture_armed) {
		nvt_gesture_irq(t);
	} else {
		nvt_scan_contacts(t);
		nvt_schedule_poll(t);
	}
	mutex_unlock(&t->io_lock);
	return IRQ_HANDLED;
}

static int nvt_panel_changed(struct notifier_block *nb, unsigned long event, void *data)
{
	struct nvt_uke_touch *t = container_of(nb, struct nvt_uke_touch, panel_notifier);
	u64 state = *(u64 *)data;
	unsigned long flags;
	bool active;
	int ret = NOTIFY_OK;

	mutex_lock(&t->ctrl);
	if (event == UKE_O82_TOUCH_MUTE || event == UKE_O82_TOUCH_UNMUTE) {
		mutex_lock(&t->io_lock);
		t->bark_muted = event == UKE_O82_TOUCH_MUTE;
		if (t->bark_muted)
			nvt_release_contacts(t);
		mutex_unlock(&t->io_lock);
		goto out;
	}
	if (event == UKE_O82_TOUCH_RETAIN) {
		if (!device_may_wakeup(&t->spi->dev) || t->removed || t->fault || t->suspended)
			goto out;
		nvt_quiesce(t);
		mutex_lock(&t->io_lock);
		spin_lock_irqsave(&t->state_lock, flags);
		t->gesture_io = true;
		t->transfer_epoch = ++t->epoch;
		spin_unlock_irqrestore(&t->state_lock, flags);
		/* OEM keeps running firmware: REK calibration cannot finish after panel off. */
		ret = t->firmware_ready ? nvt_stop_pen_scan(t) : -EAGAIN;
		if (!ret)
			ret = nvt_uke_gesture_enter(&t->io);
		spin_lock_irqsave(&t->state_lock, flags);
		t->gesture_armed = !ret;
		t->gesture_io = !ret;
		spin_unlock_irqrestore(&t->state_lock, flags);
		mutex_unlock(&t->io_lock);
		if (ret) {
			dev_warn(&t->spi->dev, "THP gesture entry failed: %d; power retention refused\n", ret);
			ret = NOTIFY_BAD;
		} else {
			nvt_irq_set(t, true);
			ret = NOTIFY_STOP;
		}
		sysfs_notify(&t->spi->dev.kobj, NULL, "gesture_wake_armed");
		goto out;
	}
	if (event == UKE_O82_TOUCH_RELEASE) {
		nvt_quiesce(t);
		mutex_lock(&t->io_lock);
		t->firmware_ready = false;
		mutex_unlock(&t->io_lock);
		sysfs_notify(&t->spi->dev.kobj, NULL, "gesture_wake_armed");
		goto out;
	}
	if (state != t->panel_state) {
		spin_lock_irqsave(&t->state_lock, flags);
		t->panel_state = state;
		t->panel_ready = false;
		t->epoch++;
		spin_unlock_irqrestore(&t->state_lock, flags);
		nvt_quiesce(t);
		mutex_lock(&t->io_lock);
		t->bark_muted = false;
		mutex_unlock(&t->io_lock);
		spin_lock_irqsave(&t->state_lock, flags);
		t->panel_ready = state & 1;
		if (t->panel_ready && !t->removed) {
			t->fault = false;
			t->recovery_budget = 1;
		}
		active = nvt_active(t);
		spin_unlock_irqrestore(&t->state_lock, flags);
		if (active)
			queue_work(system_long_wq, &t->boot_work);
	}
out:
	mutex_unlock(&t->ctrl);
	return ret;
}

static const struct drm_panel_follower_funcs nvt_follower_funcs = { };

static void nvt_wake_cleanup(void *data)
{
	device_init_wakeup(data, false);
}

static void nvt_firmware_cleanup(void *data)
{
	release_firmware(data);
}

static ssize_t gesture_wake_armed_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(t->gesture_armed));
}
static DEVICE_ATTR_RO(gesture_wake_armed);
static ssize_t input_stats_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&t->io_lock);
	ret = sysfs_emit(buf, "packets=%llu errors=%llu active=0x%x calibrated=%u ready=%u "
		"io_errors=%llu recoveries=%llu fault=%u panel_ready=%u suspended=%u irq_enabled=%u "
		"checksum_retries=%llu checksum_recovered=%llu checksum_second_reads=%llu\n",
			t->input_packets, t->input_errors, t->contacts_active,
			t->matrix.samples == NVT_UKE_CALIBRATION_FRAMES,
		t->booted && t->matrix.samples == NVT_UKE_CALIBRATION_FRAMES,
		t->io_errors, t->recovery_attempts, READ_ONCE(t->fault),
		READ_ONCE(t->panel_ready), READ_ONCE(t->suspended), READ_ONCE(t->irq_enabled),
		t->checksum_retries, t->checksum_recovered, t->checksum_second_reads);
	mutex_unlock(&t->io_lock);
	return ret;
}
static DEVICE_ATTR_RO(input_stats);

static ssize_t wet_touch_filter_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	bool enabled;

	mutex_lock(&t->io_lock);
	enabled = t->matrix.wet_filter_enabled;
	mutex_unlock(&t->io_lock);
	return sysfs_emit(buf, "%u\n", enabled);
}

static ssize_t wet_touch_filter_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	bool enabled;

	if (sysfs_streq(buf, "0"))
		enabled = false;
	else if (sysfs_streq(buf, "1"))
		enabled = true;
	else
		return -EINVAL;

	mutex_lock(&t->io_lock);
	nvt_uke_matrix_set_wet_filter(&t->matrix, enabled);
	mutex_unlock(&t->io_lock);
	return count;
}
static DEVICE_ATTR_RW(wet_touch_filter);

/* io_lock covers the complete write, ACK and value readback transaction. */
static int nvt_change_game_mode(struct nvt_uke_touch *t, bool enabled)
{
	int ret;

	if (!t->booted || nvt_ready(t))
		return -EAGAIN;
	if (t->game_known && t->game_requested == enabled)
		return 0;
	if (t->contacts_active || t->candidate_valid || t->pen_active || t->pen_scanning)
		return -EBUSY;

	t->game_known = false;
	ret = nvt_uke_game_mode(&t->io, enabled);
	if (!ret) {
		t->game_requested = enabled;
		t->game_configured = true;
		t->game_known = true;
	}
	return ret;
}

static ssize_t game_mode_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);

	guard(mutex)(&t->io_lock);
	if (!t->booted || nvt_ready(t))
		return -EAGAIN;
	if (!t->game_known)
		return -ENODATA;
	return sysfs_emit(buf, "%u\n", t->game_requested);
}

static ssize_t game_mode_store(struct device *dev,
			       struct device_attribute *attr, const char *buf, size_t count)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	int ret;
	bool enabled;

	if (sysfs_streq(buf, "0"))
		enabled = false;
	else if (sysfs_streq(buf, "1"))
		enabled = true;
	else
		return -EINVAL;

	guard(mutex)(&t->io_lock);
	ret = nvt_change_game_mode(t, enabled);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_RW(game_mode);

#ifdef CONFIG_RUST
static ssize_t edge_palm_filter_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);

	guard(mutex)(&t->io_lock);
	return sysfs_emit(buf, "%u\n", t->matrix.edge_palm_filter);
}

static ssize_t edge_palm_filter_store(struct device *dev,
				      struct device_attribute *attr, const char *buf, size_t count)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	bool enabled;

	if (sysfs_streq(buf, "0"))
		enabled = false;
	else if (sysfs_streq(buf, "1"))
		enabled = true;
	else
		return -EINVAL;

	guard(mutex)(&t->io_lock);
	if (t->matrix.edge_palm_filter == enabled)
		return count;
	if (t->contacts_active || t->candidate_valid || t->pen_active || t->pen_scanning)
		return -EBUSY;
	t->matrix.edge_palm_filter = enabled;
	return count;
}
static DEVICE_ATTR_RW(edge_palm_filter);
#endif

static struct attribute *nvt_attrs[] = {
	&dev_attr_game_mode.attr,
	&dev_attr_gesture_wake_armed.attr,
	&dev_attr_input_stats.attr,
	&dev_attr_wet_touch_filter.attr,
#ifdef CONFIG_RUST
	&dev_attr_edge_palm_filter.attr,
#endif
	NULL
};

static umode_t nvt_attr_visible(struct kobject *kobj, struct attribute *attr, int index)
{
	struct nvt_uke_touch *t = dev_get_drvdata(kobj_to_dev(kobj));

#ifdef CONFIG_RUST
	if (attr == &dev_attr_edge_palm_filter.attr &&
	    (!t || t->io.variant != NVT_UKE_CSOT))
		return 0;
#endif
	if (attr == &dev_attr_wet_touch_filter.attr &&
	    (!t || t->io.variant != NVT_UKE_CSOT))
		return 0;
	return attr->mode;
}

static const struct attribute_group nvt_group = {
	.attrs = nvt_attrs,
	.is_visible = nvt_attr_visible,
};

static const struct attribute_group *nvt_groups[] = {
	&nvt_group,
	NULL
};

static const struct input_device_id nvt_pressure_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_BUS | INPUT_DEVICE_ID_MATCH_VENDOR |
			 INPUT_DEVICE_ID_MATCH_PRODUCT,
		.bustype = BUS_BLUETOOTH, .vendor = 0x0022, .product = 0x4d80,
	},
	{}
};

static int nvt_pressure_connect(struct input_handler *handler,
				struct input_dev *dev, const struct input_device_id *id)
{
	struct input_handle *handle;
	int ret;

	/* Exclude the keyboard and any standard HID digitizer interface. */
	if (!dev->name || strcmp(dev->name, "Xiaomi Focus Pen pressure") ||
	    !test_bit(EV_MSC, dev->evbit) || !test_bit(MSC_RAW, dev->mscbit) ||
	    !test_bit(EV_ABS, dev->evbit) || !test_bit(ABS_PRESSURE, dev->absbit) ||
	    input_abs_get_min(dev, ABS_PRESSURE) || input_abs_get_max(dev, ABS_PRESSURE) != 8191)
		return -ENODEV;

	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;
	handle->name = "uke-focus-pressure";
	handle->dev = dev;
	handle->handler = handler;
	ret = input_register_handle(handle);
	if (ret)
		goto free;

	nvt_pressure_source(handler->private, true, dev->dev.parent);
	ret = input_open_device(handle);
	if (!ret)
		return 0;
	input_unregister_handle(handle);
	nvt_pressure_source(handler->private, false, NULL);
free:
	kfree(handle);
	return ret;
}

static void nvt_pressure_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	nvt_pressure_source(handle->handler->private, false, NULL);
	kfree(handle);
}

static int nvt_button_connect(struct input_handler *handler, struct input_dev *dev,
			      const struct input_device_id *id)
{
	struct input_handle *h;
	int ret;

	if (!dev->dev.parent || !test_bit(EV_KEY, dev->evbit) ||
	    !test_bit(KEY_F19, dev->keybit) || !test_bit(KEY_PAGEUP, dev->keybit) ||
	    !test_bit(KEY_PAGEDOWN, dev->keybit))
		return -ENODEV;
	h = kzalloc(sizeof(*h), GFP_KERNEL);
	if (!h)
		return -ENOMEM;
	h->name = "uke-focus-button";
	h->dev = dev;
	h->handler = handler;
	ret = input_register_handle(h);
	if (ret)
		goto free;
	ret = input_open_device(h);
	if (!ret)
		return 0;
	input_unregister_handle(h);
free:
	kfree(h);
	return ret;
}

static void nvt_button_disconnect(struct input_handle *h)
{
	struct nvt_uke_touch *t = h->handler->private;
	unsigned long flags;

	input_close_device(h);
	input_unregister_handle(h);
	spin_lock_irqsave(&t->pressure_lock, flags);
	if (t->button_owner == h) {
		t->button_owner = NULL;
		t->button_pending = false;
	}
	spin_unlock_irqrestore(&t->pressure_lock, flags);
	kfree(h);
}

static void nvt_unregister_pressure(void *data)
{
	input_unregister_handler(data);
}

static int nvt_register_pen(struct nvt_uke_touch *t, u32 mm_x, u32 mm_y)
{
	struct input_dev *input;
	int ret;

	if ((!focus_pen && !focus_pen_scan) || t->io.variant != NVT_UKE_CSOT)
		return 0;

	input = devm_input_allocate_device(&t->spi->dev);
	if (!input)
		return -ENOMEM;

	input->name = "Uke Focus Pen";
	input->id.bustype = BUS_SPI;
	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	input_set_capability(input, EV_KEY, BTN_TOUCH);
	input_set_capability(input, EV_KEY, BTN_TOOL_PEN);
	input_set_capability(input, EV_KEY, BTN_STYLUS);
	input_set_abs_params(input, ABS_PRESSURE, 0, 8191, 0, 0);
	input_set_abs_params(input, ABS_X, 0, t->prop.max_x, 0, 0);
	input_set_abs_params(input, ABS_Y, 0, t->prop.max_y, 0, 0);
	input_abs_set_res(input, ABS_X, 32000 / mm_x);
	input_abs_set_res(input, ABS_Y, 21360 / mm_y);
	if (t->prop.swap_x_y)
		swap(input->absinfo[ABS_X], input->absinfo[ABS_Y]);

	ret = input_register_device(input);
	if (ret)
		return ret;
	t->pen_input = input;
	spin_lock_init(&t->pressure_lock);
	t->pressure_handler = (struct input_handler) {
		.private = t,
		.name = "uke-focus-pressure",
		.id_table = nvt_pressure_ids,
		.connect = nvt_pressure_connect,
		.disconnect = nvt_pressure_disconnect,
		.event = nvt_pressure_event,
	};
	ret = input_register_handler(&t->pressure_handler);
	if (!ret)
		ret = devm_add_action_or_reset(&t->spi->dev, nvt_unregister_pressure,
					       &t->pressure_handler);
	if (ret) {
		dev_warn(&t->spi->dev, "Pen pressure unavailable: %d\n", ret);
		return 0;
	}
	t->button_handler = (struct input_handler) {
		.private = t,
		.name = "uke-focus-button",
		.id_table = nvt_pressure_ids,
		.connect = nvt_button_connect,
		.disconnect = nvt_button_disconnect,
		.filter = nvt_button_filter,
		.passive_observer = true,
	};
	ret = input_register_handler(&t->button_handler);
	if (!ret)
		ret = devm_add_action_or_reset(&t->spi->dev, nvt_unregister_pressure,
					       &t->button_handler);
	if (ret)
		dev_warn(&t->spi->dev, "Pen button unavailable: %d\n", ret);
	return 0;
}

static int nvt_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct gpio_desc *panel_id;
	struct nvt_uke_touch *t;
	u32 size_x, size_y;
	u32 mm_x, mm_y;
	const char *label, *supplier;
	enum nvt_uke_variant variant;
	int ret, panel_level;

	if (!of_machine_is_compatible("xiaomi,uke") || spi->max_speed_hz != 19200000 ||
	    spi->mode != SPI_MODE_0 || spi->irq <= 0 ||
	    irq_get_trigger_type(spi->irq) != IRQ_TYPE_EDGE_RISING)
		return -ENODEV;
	if (spi_max_transfer_size(spi) < NVT_UKE_WIRE_SIZE ||
	    spi_max_message_size(spi) < NVT_UKE_WIRE_SIZE)
		return dev_err_probe(dev, -EMSGSIZE, "Complete touch packet transfer required\n");
	if (device_property_read_string(dev, "novatek,firmware-variant", &supplier))
		return dev_err_probe(dev, -EINVAL, "Touch supplier identity required\n");
	ret = nvt_uke_variant_from_name(supplier);
	if (ret < 0)
		return dev_err_probe(dev, ret, "Unsupported touch supplier\n");
	variant = (enum nvt_uke_variant)ret;
	panel_id = devm_gpiod_get(dev, "panel-id", GPIOD_ASIS);
	if (IS_ERR(panel_id))
		return dev_err_probe(dev, PTR_ERR(panel_id), "Panel ID unavailable\n");
	ret = gpiod_get_direction(panel_id);
	if (ret < 0)
		return dev_err_probe(dev, ret, "Panel ID direction unavailable\n");
	panel_level = gpiod_get_value_cansleep(panel_id);
	if (panel_level < 0)
		return dev_err_probe(dev, panel_level, "Panel ID value unavailable\n");
	ret = nvt_uke_panel_id(variant, ret, panel_level);
	if (ret)
		return dev_err_probe(dev, ret, "Invalid panel-ID input for touch supplier\n");
	if (device_property_read_u32(dev, "touchscreen-size-x", &size_x) ||
	    device_property_read_u32(dev, "touchscreen-size-y", &size_y) ||
	    size_x != 32000 || size_y != 21360 ||
	    device_property_read_string(dev, "label", &label) || !*label || strlen(label) > 79 ||
	    device_property_read_u32(dev, "touchscreen-x-mm", &mm_x) ||
	    device_property_read_u32(dev, "touchscreen-y-mm", &mm_y) ||
	    mm_x < 1 || mm_x > 1000 || mm_y < 1 || mm_y > 1000)
		return dev_err_probe(dev, -EINVAL, "Bounded DT touch geometry required\n");
	t = devm_kzalloc(dev, sizeof(*t), GFP_KERNEL);
	if (!t)
		return -ENOMEM;
	t->spi = spi;
	t->game_requested = game_mode;
	t->game_configured = game_mode;
	mutex_init(&t->ctrl);
	mutex_init(&t->io_lock);
	mutex_init(&t->irq_lock);
	spin_lock_init(&t->state_lock);
	INIT_WORK(&t->boot_work, nvt_boot_worker);
	INIT_WORK(&t->charger_work, nvt_charger_worker);
	INIT_DELAYED_WORK(&t->poll_work, nvt_poll_worker);
	if (device_property_read_u32_array(dev, "novatek,column-map", t->matrix.columns, NVT_UKE_COLUMNS) ||
	    device_property_read_u32_array(dev, "novatek,row-map", t->matrix.rows, NVT_UKE_ROWS))
		return dev_err_probe(dev, -EINVAL, "Supplier electrode mapping required\n");
	t->io = (struct nvt_uke_io) {
		.context = t, .read = nvt_read, .write = nvt_write,
		.check_ready = nvt_ready, .delay_ms = nvt_delay, .sha256 = nvt_sha256,
		.variant = variant,
	};
	t->tx = devm_kmalloc(dev, NVT_UKE_WIRE_SIZE, GFP_KERNEL);
	t->rx = devm_kmalloc(dev, NVT_UKE_WIRE_SIZE, GFP_KERNEL);
	if (!t->tx || !t->rx)
		return -ENOMEM;
	/* The frame is consumed under io_lock before the next transfer. */
	t->frame = t->rx + 2;
	ret = request_firmware(&t->firmware, nvt_uke_firmware(variant), dev);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, nvt_firmware_cleanup, (void *)t->firmware);
	if (ret)
		return ret;
	ret = nvt_uke_validate_image(&t->io, t->firmware->data, t->firmware->size);
	if (ret)
		return ret;
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	ret = nvt_prepare_scan(t);
	if (ret)
		return dev_err_probe(dev, ret, "Cannot prepare touch SPI messages\n");
	t->wake_input = devm_input_allocate_device(dev);
	if (!t->wake_input)
		return -ENOMEM;
	t->wake_input->name = label;
	t->wake_input->phys = devm_kasprintf(dev, GFP_KERNEL, "%s/input0", dev_name(dev));
	if (!t->wake_input->phys)
		return -ENOMEM;
	t->wake_input->id.bustype = BUS_SPI;
	input_set_capability(t->wake_input, EV_KEY, KEY_WAKEUP);
	input_set_abs_params(t->wake_input, ABS_MT_POSITION_X, 0, size_x - 1, 0, 0);
	input_set_abs_params(t->wake_input, ABS_MT_POSITION_Y, 0, size_y - 1, 0, 0);
	input_abs_set_res(t->wake_input, ABS_MT_POSITION_X, size_x / mm_x);
	input_abs_set_res(t->wake_input, ABS_MT_POSITION_Y, size_y / mm_y);
	touchscreen_parse_properties(t->wake_input, true, &t->prop);
	ret = input_mt_init_slots(t->wake_input, NVT_UKE_CONTACTS,
				 INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED | INPUT_MT_TRACK);
	if (ret)
		return ret;
	ret = input_register_device(t->wake_input);
	if (ret)
		return ret;
	ret = nvt_register_pen(t, mm_x, mm_y);
	if (ret)
		dev_warn(dev, "Optional pen input unavailable: %d\n", ret);
	ret = device_init_wakeup(dev, device_property_present(dev, "wakeup-source"));
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, nvt_wake_cleanup, dev);
	if (ret)
		return ret;
	spi_set_drvdata(spi, t);
	ret = devm_request_threaded_irq(dev, spi->irq, NULL, nvt_irq_thread,
			IRQF_ONESHOT | IRQF_NO_AUTOEN, dev_name(dev), t);
	if (ret)
		goto error;
	t->follower.funcs = &nvt_follower_funcs;
	ret = drm_panel_add_follower(dev, &t->follower);
	if (ret)
		goto free_irq;
	if (!device_link_add(dev, t->follower.panel->dev, DL_FLAG_AUTOREMOVE_CONSUMER)) {
		ret = -ENODEV;
		goto follower;
	}
	t->supply_notifier.notifier_call = nvt_supply_changed;
	ret = power_supply_reg_notifier(&t->supply_notifier);
	if (ret)
		goto follower;
	t->panel_notifier.notifier_call = nvt_panel_changed;
	ret = uke_o82_touch_register(t->follower.panel, &t->panel_notifier);
	if (!ret)
		return 0;
	power_supply_unreg_notifier(&t->supply_notifier);
	nvt_quiesce(t);
follower:
	drm_panel_remove_follower(&t->follower);
free_irq:
	devm_free_irq(dev, spi->irq, t);
error:
	spi_set_drvdata(spi, NULL);
	return dev_err_probe(dev, ret, "Native touch registration failed\n");
}

static void nvt_remove(struct spi_device *spi)
{
	struct nvt_uke_touch *t = spi_get_drvdata(spi);
	unsigned long flags;

	mutex_lock(&t->ctrl);
	spin_lock_irqsave(&t->state_lock, flags);
	t->removed = true;
	t->epoch++;
	spin_unlock_irqrestore(&t->state_lock, flags);
	mutex_unlock(&t->ctrl);
	uke_o82_touch_unregister(t->follower.panel, &t->panel_notifier);
	power_supply_unreg_notifier(&t->supply_notifier);
	nvt_quiesce(t);
	devm_free_irq(&spi->dev, spi->irq, t);
	drm_panel_remove_follower(&t->follower);
	spi_set_drvdata(spi, NULL);
}

static int nvt_suspend(struct device *dev)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	unsigned long flags;
	int ret = 0;

	mutex_lock(&t->ctrl);
	if (t->irq_wake) {
		ret = -EBUSY;
		goto out;
	}
	if (t->gesture_armed && device_may_wakeup(dev) && !t->removed) {
		ret = enable_irq_wake(t->spi->irq);
		if (ret)
			goto out;
		t->irq_wake = true;
		/* Drain a gesture read before making SPI inaccessible. */
		mutex_lock(&t->io_lock);
		t->gesture_pending = false;
	}
	spin_lock_irqsave(&t->state_lock, flags);
	t->suspended = true;
	if (!t->irq_wake)
		t->epoch++;
	spin_unlock_irqrestore(&t->state_lock, flags);
	if (t->irq_wake) {
		mutex_unlock(&t->io_lock);
	} else {
		nvt_quiesce(t);
		mutex_lock(&t->io_lock);
		t->firmware_ready = false;
		mutex_unlock(&t->io_lock);
	}
out:
	mutex_unlock(&t->ctrl);
	return ret;
}

static int nvt_resume(struct device *dev)
{
	struct nvt_uke_touch *t = dev_get_drvdata(dev);
	unsigned long flags;
	bool active;
	int ret;

	mutex_lock(&t->ctrl);
	mutex_lock(&t->io_lock);
	if (t->irq_wake) {
		ret = disable_irq_wake(t->spi->irq);
		if (ret) {
			t->gesture_pending = false;
			mutex_unlock(&t->io_lock);
			mutex_unlock(&t->ctrl);
			return ret;
		}
		t->irq_wake = false;
	}
	spin_lock_irqsave(&t->state_lock, flags);
	t->suspended = false;
	if (!t->gesture_armed) {
		t->epoch++;
		if (t->panel_ready && !t->removed) {
			t->fault = false;
			t->recovery_budget = 1;
		}
	}
	active = nvt_active(t);
	spin_unlock_irqrestore(&t->state_lock, flags);
	if (t->gesture_pending) {
		t->gesture_pending = false;
		nvt_gesture_irq(t);
	}
	mutex_unlock(&t->io_lock);
	if (active)
		queue_work(system_long_wq, &t->boot_work);
	mutex_unlock(&t->ctrl);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(nvt_pm_ops, nvt_suspend, nvt_resume);

static void nvt_shutdown(struct spi_device *spi)
{
	struct nvt_uke_touch *t = spi_get_drvdata(spi);
	unsigned long flags;

	mutex_lock(&t->ctrl);
	spin_lock_irqsave(&t->state_lock, flags);
	t->removed = true;
	t->suspended = true;
	t->epoch++;
	spin_unlock_irqrestore(&t->state_lock, flags);
	nvt_quiesce(t);
	mutex_unlock(&t->ctrl);
}

static const struct of_device_id nvt_matches[] = {
	{ .compatible = "novatek,nt36532-uke-touch" }, { }
};
MODULE_DEVICE_TABLE(of, nvt_matches);

static const struct spi_device_id nvt_spi_ids[] = {
	{ "nt36532-uke-touch", 0 }, { }
};
MODULE_DEVICE_TABLE(spi, nvt_spi_ids);

static struct spi_driver nvt_driver = {
	.driver = {
		.name = "nt36532-uke-touch",
		.of_match_table = nvt_matches,
		.pm = pm_sleep_ptr(&nvt_pm_ops),
		.dev_groups = nvt_groups,
	},
	.probe = nvt_probe,
	.remove = nvt_remove,
	.shutdown = nvt_shutdown,
	.id_table = nvt_spi_ids,
};
module_spi_driver(nvt_driver);
MODULE_FIRMWARE("qcom/uke/touch/csot/normal.bin");
MODULE_FIRMWARE("qcom/uke/touch/tm/normal.bin");
MODULE_DESCRIPTION("Uke NT36532 signed raw THP packet transport");
MODULE_LICENSE("GPL");
