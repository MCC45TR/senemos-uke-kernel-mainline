/* SPDX-License-Identifier: GPL-2.0-only */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM uke_psci

#if !defined(_TRACE_UKE_PSCI_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_UKE_PSCI_H

#include <linux/tracepoint.h>

/* rc is the Linux result, not an unmodified PSCI firmware status. */
TRACE_EVENT(uke_psci_idle_result,
	TP_PROTO(unsigned int cpu, int idx, u32 state, bool domain, bool s2idle,
		 bool selected, bool called, int runtime_rc, int rc),
	TP_ARGS(cpu, idx, state, domain, s2idle, selected, called, runtime_rc, rc),
	TP_STRUCT__entry(
		__field(unsigned int, cpu_id)
		__field(int, idx)
		__field(u32, state)
		__field(bool, domain)
		__field(bool, s2idle)
		__field(bool, selected)
		__field(bool, called)
		__field(int, runtime_rc)
		__field(int, rc)
	),
	TP_fast_assign(
		__entry->cpu_id = cpu;
		__entry->idx = idx;
		__entry->state = state;
		__entry->domain = domain;
		__entry->s2idle = s2idle;
		__entry->selected = selected;
		__entry->called = called;
		__entry->runtime_rc = runtime_rc;
		__entry->rc = rc;
	),
	TP_printk("cpu_id=%u idx=%d state=0x%x domain=%d s2idle=%d selected=%d called=%d runtime_rc=%d rc=%d",
		  __entry->cpu_id, __entry->idx, __entry->state, __entry->domain,
		  __entry->s2idle, __entry->selected, __entry->called,
		  __entry->runtime_rc, __entry->rc)
);

#endif

#include <trace/define_trace.h>
