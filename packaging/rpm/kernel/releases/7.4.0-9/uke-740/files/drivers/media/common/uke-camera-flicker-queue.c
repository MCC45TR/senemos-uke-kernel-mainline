// SPDX-License-Identifier: GPL-2.0-only
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/iio/uke-ssc-flicker.h>
#include <linux/kfifo.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <media/uke-camera-flicker-queue.h>

#define UKE_FLICKER_QUEUE_DEPTH 4

struct uke_camera_flicker_sample {
	u8 data[UKE_SSC_FLICKER_SCAN_BYTES];
};

struct uke_camera_flicker_queue {
	struct device *supplier;
	struct uke_ssc_flicker_sink sink;
	struct work_struct work;
	spinlock_t lock;
	DECLARE_KFIFO(packets, struct uke_camera_flicker_sample, UKE_FLICKER_QUEUE_DEPTH);
	struct uke_camera_flicker_sample current_packet;
	uke_camera_flicker_receive receive;
	void *context;
	u64 epoch;
	bool active, discontinuity;
};

/* The report callback holds the SSC state lock, so queue work and return. */
static void uke_camera_flicker_publish(struct uke_ssc_flicker_sink *sink, const u8 *sample)
{
	struct uke_camera_flicker_queue *queue =
		container_of(sink, struct uke_camera_flicker_queue, sink);
	const struct uke_camera_flicker_sample *packet = (const void *)sample;
	unsigned long flags;

	spin_lock_irqsave(&queue->lock, flags);
	if (!queue->active)
		goto unlock;
	if (!packet || kfifo_is_full(&queue->packets)) {
		kfifo_reset(&queue->packets);
		queue->epoch++;
		queue->discontinuity = true;
	}
	if (packet)
		kfifo_in(&queue->packets, packet, 1);
	queue_work(system_unbound_wq, &queue->work);
unlock:
	spin_unlock_irqrestore(&queue->lock, flags);
}

bool uke_camera_flicker_queue_current(struct uke_camera_flicker_queue *queue, u64 epoch)
{
	unsigned long flags;
	bool valid;

	spin_lock_irqsave(&queue->lock, flags);
	valid = queue->active && queue->epoch == epoch;
	spin_unlock_irqrestore(&queue->lock, flags);
	return valid;
}

static void uke_camera_flicker_work(struct work_struct *work)
{
	struct uke_camera_flicker_queue *queue = container_of(work, typeof(*queue), work);
	unsigned int budget = UKE_FLICKER_QUEUE_DEPTH + 1;
	unsigned long flags;

	while (budget--) {
		const u8 *sample = NULL;
		u64 epoch;

		spin_lock_irqsave(&queue->lock, flags);
		if (!queue->active) {
			spin_unlock_irqrestore(&queue->lock, flags);
			return;
		}
		epoch = queue->epoch;
		if (queue->discontinuity) {
			queue->discontinuity = false;
		} else if (kfifo_out(&queue->packets, &queue->current_packet, 1)) {
			sample = queue->current_packet.data;
		} else {
			spin_unlock_irqrestore(&queue->lock, flags);
			return;
		}
		spin_unlock_irqrestore(&queue->lock, flags);

		if (uke_camera_flicker_queue_current(queue, epoch))
			queue->receive(queue->context, sample, epoch);
	}
	spin_lock_irqsave(&queue->lock, flags);
	if (queue->active && (queue->discontinuity || !kfifo_is_empty(&queue->packets)))
		queue_work(system_unbound_wq, &queue->work);
	spin_unlock_irqrestore(&queue->lock, flags);
}

struct uke_camera_flicker_queue *
uke_camera_flicker_queue_alloc(struct device *supplier, uke_camera_flicker_receive receive,
			       void *context)
{
	struct uke_camera_flicker_queue *queue;

	if (IS_ERR_OR_NULL(supplier) || !receive)
		return ERR_PTR(-EINVAL);
	queue = kzalloc(sizeof(*queue), GFP_KERNEL);
	if (!queue)
		return ERR_PTR(-ENOMEM);
	queue->supplier = get_device(supplier);
	queue->sink.publish = uke_camera_flicker_publish;
	queue->receive = receive;
	queue->context = context;
	spin_lock_init(&queue->lock);
	INIT_KFIFO(queue->packets);
	INIT_WORK(&queue->work, uke_camera_flicker_work);
	return queue;
}

int uke_camera_flicker_queue_start(struct uke_camera_flicker_queue *queue)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&queue->lock, flags);
	if (queue->active) {
		spin_unlock_irqrestore(&queue->lock, flags);
		return -EBUSY;
	}
	queue->epoch++;
	queue->active = true;
	spin_unlock_irqrestore(&queue->lock, flags);

	ret = uke_ssc_flicker_start(queue->supplier, &queue->sink);
	if (ret) {
		spin_lock_irqsave(&queue->lock, flags);
		queue->active = false;
		queue->epoch++;
		spin_unlock_irqrestore(&queue->lock, flags);
	}
	return ret;
}

void uke_camera_flicker_queue_stop(struct uke_camera_flicker_queue *queue)
{
	unsigned long flags;
	bool active;

	spin_lock_irqsave(&queue->lock, flags);
	active = queue->active;
	queue->active = false;
	queue->epoch++;
	queue->discontinuity = false;
	kfifo_reset(&queue->packets);
	spin_unlock_irqrestore(&queue->lock, flags);
	if (active)
		uke_ssc_flicker_stop(queue->supplier, &queue->sink);
}

void uke_camera_flicker_queue_free(struct uke_camera_flicker_queue *queue)
{
	uke_camera_flicker_queue_stop(queue);
	cancel_work_sync(&queue->work);
	put_device(queue->supplier);
	kfree(queue);
}
