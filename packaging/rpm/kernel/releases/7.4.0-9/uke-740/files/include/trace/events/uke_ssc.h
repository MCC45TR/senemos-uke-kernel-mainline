/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_ssc

#if !defined(_TRACE_UKE_SSC_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_SSC_H

#include <linux/tracepoint.h>

/* Filter result before staging or publication. No samples or firmware IDs. */
TRACE_EVENT(uke_ssc_motion,
	TP_PROTO(bool gyro, u64 generation, u64 revision, u64 ticks, u64 published,
		 bool active, int rc),
	TP_ARGS(gyro, generation, revision, ticks, published, active, rc),
	TP_STRUCT__entry(
		__field(u64, generation)
		__field(u64, revision)
		__field(u64, ticks)
		__field(u64, published)
		__field(int, rc)
		__field(bool, gyro)
		__field(bool, active)
	),
	TP_fast_assign(
		__entry->gyro = gyro;
		__entry->generation = generation;
		__entry->revision = revision;
		__entry->ticks = ticks;
		__entry->published = published;
		__entry->active = active;
		__entry->rc = rc;
	),
	TP_printk("gyro=%d generation=%llu revision=%llu ticks=%llu published=%llu active=%d rc=%d",
		  __entry->gyro, __entry->generation, __entry->revision,
		  __entry->ticks, __entry->published, __entry->active, __entry->rc)
);

#endif

#include <trace/define_trace.h>
