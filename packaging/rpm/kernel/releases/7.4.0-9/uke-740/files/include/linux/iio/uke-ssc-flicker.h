/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_IIO_UKE_SSC_FLICKER_H
#define _LINUX_IIO_UKE_SSC_FLICKER_H

#include <linux/types.h>

struct device;
struct device_node;

#define UKE_SSC_FLICKER_SCAN_BYTES 1024

struct uke_ssc_flicker_sink {
	/*
	 * Called under the SSC state spinlock. Copy the sample and queue work;
	 * it is only valid for that invocation. NULL invalidates the stream
	 * epoch. Never sleep or invoke any SSC or camera control from here.
	 */
	void (*publish)(struct uke_ssc_flicker_sink *sink, const u8 *sample);
};

/*
 * Link a consumer to the SSC controller DT node. The caller owns a device
 * reference to the returned supplier; driver-core teardown removes the
 * consumer and the dependency before the supplier.
 * Start and stop are sleepable. After stop the consumer cancels its own
 * queued work before freeing the sink or its private data.
 */
struct device *uke_ssc_flicker_link(struct device *consumer, struct device_node *node);
int uke_ssc_flicker_start(struct device *supplier, struct uke_ssc_flicker_sink *sink);
void uke_ssc_flicker_stop(struct device *supplier, struct uke_ssc_flicker_sink *sink);

#endif
