/* SPDX-License-Identifier: GPL-2.0-or-later */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_touch

#if !defined(_TRACE_UKE_TOUCH_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_TOUCH_H

#include <linux/tracepoint.h>

/* CLOCK_MONOTONIC bounds for a driver scan that reached input_sync().
 * No coordinates, key data, pressure values or tracking identifiers.
 */
TRACE_EVENT(uke_touch_scan,
	TP_PROTO(u64 begin_ns, u64 sync_ns),
	TP_ARGS(begin_ns, sync_ns),
	TP_STRUCT__entry(
		__field(u64, begin_ns)
		__field(u64, sync_ns)
	),
	TP_fast_assign(
		__entry->begin_ns = begin_ns;
		__entry->sync_ns = sync_ns;
	),
	TP_printk("begin_ns=%llu sync_ns=%llu", __entry->begin_ns, __entry->sync_ns)
);

#endif

#include <trace/define_trace.h>
