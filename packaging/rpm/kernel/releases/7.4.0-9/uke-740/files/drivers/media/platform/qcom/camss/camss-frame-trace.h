/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM camss_frame

#if !defined(_CAMSS_FRAME_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _CAMSS_FRAME_TRACE_H

#include <linux/tracepoint.h>

TRACE_EVENT(camss_7675_rdi_irq,
	TP_PROTO(u8 csid, u8 port, u32 status, bool done, u64 sof,
		 u64 previous_sof, u64 eof, u64 previous_eof),
	TP_ARGS(csid, port, status, done, sof, previous_sof, eof, previous_eof),
	TP_STRUCT__entry(
		__field(u8, csid)
		__field(u8, port)
		__field(u32, status)
		__field(bool, done)
		__field(u64, sof)
		__field(u64, previous_sof)
		__field(u64, eof)
		__field(u64, previous_eof)
	),
	TP_fast_assign(
		__entry->csid = csid;
		__entry->port = port;
		__entry->status = status;
		__entry->done = done;
		__entry->sof = sof;
		__entry->previous_sof = previous_sof;
		__entry->eof = eof;
		__entry->previous_eof = previous_eof;
	),
	TP_printk("csid=%u rdi=%u status=%#x done=%u sof=%llu prev_sof=%llu eof=%llu prev_eof=%llu",
		  __entry->csid, __entry->port, __entry->status, __entry->done,
		  __entry->sof, __entry->previous_sof, __entry->eof,
		  __entry->previous_eof)
);

TRACE_EVENT(camss_7675_rdi_done,
	TP_PROTO(u8 vfe, u8 port, u32 next_sequence, u8 present, u8 matched),
	TP_ARGS(vfe, port, next_sequence, present, matched),
	TP_STRUCT__entry(
		__field(u8, vfe)
		__field(u8, port)
		__field(u32, next_sequence)
		__field(u8, present)
		__field(u8, matched)
	),
	TP_fast_assign(
		__entry->vfe = vfe;
		__entry->port = port;
		__entry->next_sequence = next_sequence;
		__entry->present = present;
		__entry->matched = matched;
	),
	TP_printk("vfe=%u rdi=%u next_sequence=%u slots=%#x matches=%#x",
		  __entry->vfe, __entry->port, __entry->next_sequence,
		  __entry->present, __entry->matched)
);

TRACE_EVENT(camss_7675_ipp_done,
	TP_PROTO(u8 csid, u32 groups, u32 frame_id, u64 eof, u64 previous_eof,
		 bool stable, u64 sof, u64 previous_sof, bool stable_sof),
	TP_ARGS(csid, groups, frame_id, eof, previous_eof, stable, sof, previous_sof, stable_sof),
	TP_STRUCT__entry(
		__field(u8, csid)
		__field(u32, groups)
		__field(u32, frame_id)
		__field(u64, eof)
		__field(u64, previous_eof)
		__field(bool, stable)
		__field(u64, sof)
		__field(u64, previous_sof)
		__field(bool, stable_sof)
	),
	TP_fast_assign(
		__entry->csid = csid;
		__entry->groups = groups;
		__entry->frame_id = frame_id;
		__entry->eof = eof;
		__entry->previous_eof = previous_eof;
		__entry->stable = stable;
		__entry->sof = sof;
		__entry->previous_sof = previous_sof;
		__entry->stable_sof = stable_sof;
	),
	TP_printk("csid=%u groups=%#x frame_id=%u eof=%llu prev_eof=%llu stable=%u sof=%llu prev_sof=%llu stable_sof=%u",
		  __entry->csid, __entry->groups, __entry->frame_id, __entry->eof,
		  __entry->previous_eof, __entry->stable,
		  __entry->sof, __entry->previous_sof, __entry->stable_sof)
);

#endif

#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE camss-frame-trace
#include <trace/define_trace.h>
