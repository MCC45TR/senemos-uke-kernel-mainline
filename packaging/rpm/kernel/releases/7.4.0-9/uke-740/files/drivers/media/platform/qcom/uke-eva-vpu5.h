/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_EVA_VPU5_H
#define UKE_EVA_VPU5_H

#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/interrupt.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/types.h>

#include "uke-eva-hfi.h"

struct reset_control;
struct uke_eva_dma;
struct uke_eva_pas;

enum uke_eva_vpu5_reply_kind {
	UKE_EVA_VPU5_SYS_INIT,
	UKE_EVA_VPU5_SESSION,
	UKE_EVA_VPU5_DME_CONTROL,
	UKE_EVA_VPU5_DME_FRAME,
};

enum uke_eva_dme_state {
	UKE_EVA_DME_UNCONFIGURED,
	UKE_EVA_DME_CONFIGURED,
	UKE_EVA_DME_RUNNING,
	UKE_EVA_DME_STOPPED,
};

struct uke_eva_vpu5_expected_reply {
	enum uke_eva_vpu5_reply_kind kind;
	enum uke_eva_hfi_session_transition step;
	u32 session;
	u64 transaction;
	u32 message;
};

struct uke_eva_vpu5 {
	void __iomem *regs;
	struct reset_control *xo;
	struct uke_eva_dma *queues;
	struct uke_eva_pas *pas;
	struct mutex lock;
	spinlock_t reply_lock;
	struct completion reply;
	atomic_t result;
	atomic_t watchdog;
	atomic_t hfi_disabled;
	int hfi_irq;
	int watchdog_irq;
	u32 ctrl_status;
	bool irqs_armed;
	bool unmasked;
	bool attempted;
	bool issued;
	bool doorbell_sent;
	u32 session_cookie;
	enum uke_eva_dme_state dme_state;
	u32 dme_stream;
	u64 dme_transaction;
	struct uke_eva_vpu5_expected_reply expected;
	u8 message[UKE_EVA_MSG_MAX_BYTES];
};

/*
 * The future platform owner keeps both fitted domains, their clocks and
 * the MMIO mapping active throughout the exchange and stop path. It owns
 * level-high IRQs hfi (threaded/ONESHOT) and watchdog, and serializes the
 * externally requested start/stop and drains both IRQs before DMA release.
 * Both Linux IRQs are requested with NO_AUTOEN and passed here disabled.
 * The owner serializes arm, start and disarm, outside of link->lock.
 * The released XO handle is borrowed.
 * Allocate link as part of a heap-backed, bound owner.
 */
int uke_eva_vpu5_init(struct uke_eva_vpu5 *link, struct uke_eva_pas *pas,
		      struct uke_eva_dma *queues, struct reset_control *xo,
		      void __iomem *regs, size_t register_bytes,
		      int hfi_irq, int watchdog_irq);
int uke_eva_vpu5_mask_irqs(struct uke_eva_vpu5 *link, bool masked);
int uke_eva_vpu5_arm_irqs(struct uke_eva_vpu5 *link);
int uke_eva_vpu5_disarm_irqs(struct uke_eva_vpu5 *link);
/* The owner has suspended authenticated firmware and drained remote DMA. */
int uke_eva_vpu5_quiesce_cpu(struct uke_eva_vpu5 *link);
/* Requires PAS stopped and the engine power retained. */
int uke_eva_vpu5_retire(struct uke_eva_vpu5 *link);
/* Caller owns the XO lease and keeps the controller clock running. */
int uke_eva_vpu5_prepare_engine_stop(struct uke_eva_vpu5 *link);
int uke_eva_vpu5_start(struct uke_eva_vpu5 *link, u64 cookie);
/* The platform owner serializes the session and all of its DMA against stop. */
int uke_eva_vpu5_open_session(struct uke_eva_vpu5 *link, u32 cookie);
/* The active session owns the kernel-built DME configuration and work buffers. */
int uke_eva_vpu5_configure_dme(struct uke_eva_vpu5 *link, u8 *config, size_t bytes);
int uke_eva_vpu5_start_dme(struct uke_eva_vpu5 *link);
/* The owner retains all mapped ranges through exchange and terminal DMA retirement. */
int uke_eva_vpu5_submit_dme(struct uke_eva_vpu5 *link,
			   const struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT]);
int uke_eva_vpu5_stop_dme(struct uke_eva_vpu5 *link);
int uke_eva_vpu5_close_session(struct uke_eva_vpu5 *link);
int uke_eva_vpu5_test_session(struct uke_eva_vpu5 *link, u32 cookie);
irqreturn_t uke_eva_vpu5_hfi_thread(int irq, void *data);
irqreturn_t uke_eva_vpu5_watchdog(int irq, void *data);

#endif
