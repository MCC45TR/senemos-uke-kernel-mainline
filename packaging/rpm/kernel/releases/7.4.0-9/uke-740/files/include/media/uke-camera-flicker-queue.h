/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MEDIA_UKE_CAMERA_FLICKER_QUEUE_H
#define _MEDIA_UKE_CAMERA_FLICKER_QUEUE_H

#include <linux/types.h>

struct device;
struct uke_camera_flicker_queue;

/*
 * The receiver runs in sleepable work. A NULL packet separates sensor
 * epochs. Check the epoch again under the consumer's control lock before
 * applying a decision. The sample remains valid until the callback returns.
 */
typedef void (*uke_camera_flicker_receive)(void *context, const u8 *sample, u64 epoch);

struct uke_camera_flicker_queue *
uke_camera_flicker_queue_alloc(struct device *supplier, uke_camera_flicker_receive receive,
			       void *context);
int uke_camera_flicker_queue_start(struct uke_camera_flicker_queue *queue);
void uke_camera_flicker_queue_stop(struct uke_camera_flicker_queue *queue);
bool uke_camera_flicker_queue_current(struct uke_camera_flicker_queue *queue, u64 epoch);

/*
 * The caller serializes start, stop, and free. Free joins outstanding work,
 * so call it outside any lock used by the receiver.
 */
void uke_camera_flicker_queue_free(struct uke_camera_flicker_queue *queue);

#endif
