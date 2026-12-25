/* SPDX-License-Identifier: GPL-2.0 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM qcom_sysmon

#if !defined(_TRACE_QCOM_SYSMON_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_QCOM_SYSMON_H

#include <linux/tracepoint.h>

TRACE_EVENT(qcom_sysmon_shutdown_step,
	TP_PROTO(const char *subsystem, const char *step, int status),
	TP_ARGS(subsystem, step, status),

	TP_STRUCT__entry(
		__string(subsystem, subsystem)
		__string(step, step)
		__field(int, status)
	),

	TP_fast_assign(
		__assign_str(subsystem);
		__assign_str(step);
		__entry->status = status;
	),

	TP_printk("subsystem=%s step=%s status=%d",
		  __get_str(subsystem), __get_str(step), __entry->status)
);

#endif

#include <trace/define_trace.h>
