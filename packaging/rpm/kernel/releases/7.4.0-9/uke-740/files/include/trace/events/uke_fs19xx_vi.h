/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_fs19xx_vi

#if !defined(_TRACE_UKE_FS19XX_VI_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_FS19XX_VI_H

#include <linux/tracepoint.h>

TRACE_EVENT(uke_vi_format,
	TP_PROTO(int result, bool descriptor_present, const u32 *descriptor),
	TP_ARGS(result, descriptor_present, descriptor),
	TP_STRUCT__entry(
		__field(int, result)
		__field(bool, descriptor_present)
		__array(u32, descriptor, 8)
	),
	TP_fast_assign(
		__entry->result = result;
		__entry->descriptor_present = descriptor_present;
		memcpy(__entry->descriptor, descriptor, sizeof(__entry->descriptor));
	),
	TP_printk("result=%d descriptor_present=%d type=%u id=0x%08x size=%u rate=%u width=0x%08x word=0x%08x layout=0x%08x channels=0x%08x",
		  __entry->result, __entry->descriptor_present,
		  __entry->descriptor[0], __entry->descriptor[1],
		  __entry->descriptor[2], __entry->descriptor[3],
		  __entry->descriptor[4], __entry->descriptor[5],
		  __entry->descriptor[6], __entry->descriptor[7])
);

TRACE_EVENT(uke_vi_read_done,
	TP_PROTO(int result, bool valid_format, bool changed_format,
		 bool counts_valid, u32 pcm_bytes, u32 dsp_frames),
	TP_ARGS(result, valid_format, changed_format, counts_valid, pcm_bytes, dsp_frames),
	TP_STRUCT__entry(
		__field(int, result)
		__field(bool, valid_format)
		__field(bool, changed_format)
		__field(bool, counts_valid)
		__field(u32, pcm_bytes)
		__field(u32, dsp_frames)
	),
	TP_fast_assign(
		__entry->result = result;
		__entry->valid_format = valid_format;
		__entry->changed_format = changed_format;
		__entry->counts_valid = counts_valid;
		__entry->pcm_bytes = pcm_bytes;
		__entry->dsp_frames = dsp_frames;
	),
	TP_printk("result=%d valid_format=%d changed_format=%d counts_valid=%d pcm_bytes=%u dsp_frames=%u",
		  __entry->result, __entry->valid_format, __entry->changed_format,
		  __entry->counts_valid, __entry->pcm_bytes, __entry->dsp_frames)
);

#endif /* _TRACE_UKE_FS19XX_VI_H */

#include <trace/define_trace.h>
