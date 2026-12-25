/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_cpucp_log

#if !defined(_TRACE_UKE_CPUCP_LOG_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_CPUCP_LOG_H

#include <linux/tracepoint.h>

TRACE_EVENT(uke_cpucp_log_chunk,
	TP_PROTO(u64 sequence, u64 boottime_ns, u32 offset, u32 total,
		 const u8 *data, u32 length),
	TP_ARGS(sequence, boottime_ns, offset, total, data, length),
	TP_STRUCT__entry(
		__field(u64, sequence)
		__field(u64, boottime_ns)
		__field(u32, offset)
		__field(u32, total)
		__dynamic_array(u8, data, length)
	),
	TP_fast_assign(
		__entry->sequence = sequence;
		__entry->boottime_ns = boottime_ns;
		__entry->offset = offset;
		__entry->total = total;
		memcpy(__get_dynamic_array(data), data, length);
	),
	TP_printk("sequence=%llu boottime_ns=%llu offset=%u total=%u data=%s",
		  __entry->sequence, __entry->boottime_ns, __entry->offset,
		  __entry->total, __print_hex_str(__get_dynamic_array(data),
						__get_dynamic_array_len(data)))
);

#endif
#include <trace/define_trace.h>
