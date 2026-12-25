/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_bcl

#if !defined(_TRACE_UKE_BCL_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_BCL_H

#include <linux/tracepoint.h>

TRACE_EVENT(uke_bcl_level,
	TP_PROTO(unsigned int level, bool active, u64 start_ns, u64 end_ns,
		 long mv, long ma, int mv_err, int ma_err),
	TP_ARGS(level, active, start_ns, end_ns, mv, ma, mv_err, ma_err),
	TP_STRUCT__entry(
		__field(unsigned int, level)
		__field(bool, active)
		__field(u64, start_ns)
		__field(u64, end_ns)
		__field(long, mv)
		__field(long, ma)
		__field(int, mv_err)
		__field(int, ma_err)
	),
	TP_fast_assign(
		__entry->level = level;
		__entry->active = active;
		__entry->start_ns = start_ns;
		__entry->end_ns = end_ns;
		__entry->mv = mv;
		__entry->ma = ma;
		__entry->mv_err = mv_err;
		__entry->ma_err = ma_err;
	),
	TP_printk("level=%u active=%d start_ns=%llu end_ns=%llu mv=%ld ma=%ld mv_err=%d ma_err=%d",
		  __entry->level, __entry->active, __entry->start_ns, __entry->end_ns,
		  __entry->mv, __entry->ma, __entry->mv_err, __entry->ma_err)
);

#endif

#include <trace/define_trace.h>
