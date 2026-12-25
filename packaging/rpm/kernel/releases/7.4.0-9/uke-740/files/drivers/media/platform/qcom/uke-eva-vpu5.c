/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Cliffs CVP VPU5 register and IRQ sequence derived from cvp_hfi_io.h,
 * cvp_hfi.c and msm_cvp_platform.c, all GPL-2.0-only.
 * Copyright (c) 2018-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2023-2025, Qualcomm Innovation Center, Inc. All rights reserved.
 */
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/of.h>
#include <linux/printk.h>
#include <linux/reset.h>
#include <linux/sizes.h>

#include "uke-eva-dma.h"
#include "uke-eva-pas.h"
#include "uke-eva-vpu5.h"

#define EVA_SS_IRQ_MASK 0x000004
#define EVA_HFI_IRQ_ACK 0x0a001c
#define EVA_HFI_CTRL_INIT 0x0a0048
#define EVA_HFI_CTRL_STATUS 0x0a004c
#define EVA_HFI_H2X_ENABLE 0x0a0148
#define EVA_HFI_DOORBELL 0x0a0150
#define EVA_HFI_X2RPMH 0x0a0168
#define EVA_HFI_IRQ_STATUS 0x0b000c
#define EVA_HFI_IRQ_MASK 0x0b0010
#define EVA_HFI_CTRL_READY BIT(0)
#define EVA_HFI_CTRL_ERROR GENMASK(7, 1)
#define EVA_HFI_CTRL_BAD_UC 0x04
#define EVA_HFI_IRQ_CPU BIT(2)
#define EVA_HFI_IRQ_WATCHDOG BIT(3)
#define EVA_HFI_IRQ_FATAL (BIT(5) | BIT(6))
#define EVA_SS_IRQ_WATCHDOG BIT(8)
#define EVA_HFI_REPLY_PENDING (-EINPROGRESS)
#define EVA_HFI_CTRL_TIMEOUT_US 500000
#define EVA_HFI_REPLY_TIMEOUT_MS 2000
#define EVA_HFI_MSG_BUDGET 16

#define EVA_CC_ENGINE_GDSC	0x0f8078
#define EVA_CC_ENGINE_CBCR	0x0f8090
#define EVA_CC_CORE_GDSC	0x0f80cc
#define EVA_CC_CORE_CBCR	0x0f80e0
#define EVA_CC_GDSC_ON		BIT(31)
#define EVA_CC_GDSC_HW_CTRL	BIT(1)
#define EVA_CC_CBCR_OFF		BIT(31)
#define EVA_SS_IDLE_STATUS	0x000050
#define EVA_SS_DMA_IDLE		BIT(22)
#define EVA_NOC_RESET_ACK	0x01f004
#define EVA_CPU_NOC_LPI_CONTROL	0x0b005c
#define EVA_CPU_NOC_LPI_STATUS	0x0b0060
#define EVA_CPU_NOC_QACCEPT	BIT(0)
#define EVA_CPU_NOC_QDENY	BIT(1)
#define EVA_CPU_NOC_QACTIVE	BIT(2)
#define EVA_CPU_NOC_ATTEMPTS	2000
#define EVA_DEBUG_LPI_CONTROL	0x0b0054
#define EVA_DEBUG_LPI_STATUS	0x0b0058
#define EVA_AXI_CLOCK_CONFIG	0x0c0014
#define EVA_PDXFIFO_RESET	0x0c0018
#define EVA_DEBUG_LPI_TIMEOUT_US 100000
#define EVA_AON_WRAPPER_SPARE	0x0e0028
#define EVA_AON_XO_BUSY		BIT(1)
#define EVA_WRAPPER_CORE_CONFIG	0x0b0088
#define EVA_HFI_AXI4_QOS	0x0a013c
#define EVA_NOC_CPU_ERROR_CTL	0x0d0008
#define EVA_NOC_CPU_FAULT_EN	0x0d0240
#define EVA_NOC_CORE_ERROR_CTL	0x010008
#define EVA_NOC_CORE_FAULT_EN	0x010240

/*
 * Cliffs selects the Palawan QoS values. The RGE, GCE and CDM bases include
 * the Cliffs offsets 0x200, 0xe00 and 0x1a00 from msm_cvp_platform.c.
 */
static const u32 eva_cliffs_qos_ports[] = { 0x013200, 0x014200, 0x015200 };
static const struct {
	u32 offset;
	u32 value;
} eva_cliffs_port_qos[] = {
	{ 0x30, 0x33333333 },
	{ 0x34, 0x33333333 },
	{ 0x38, 0x1003 },
	{ 0x40, 0 },
	{ 0x48, 0xffff },
};

/* The platform owner holds both domains and all clocks. XO is acquired. */
static int eva_vpu5_prepare_powered(u8 __iomem *base)
{
	unsigned int port, entry;

	if (!(readl(base + EVA_CC_ENGINE_GDSC) & EVA_CC_GDSC_ON) ||
	    (readl(base + EVA_CC_ENGINE_CBCR) & EVA_CC_CBCR_OFF) ||
	    !(readl(base + EVA_CC_CORE_GDSC) & EVA_CC_GDSC_ON) ||
	    (readl(base + EVA_CC_CORE_CBCR) & EVA_CC_CBCR_OFF))
		return -EHOSTDOWN;

	if (readl(base + EVA_AON_WRAPPER_SPARE) & EVA_AON_XO_BUSY) {
		usleep_range(2000, 3000);
		if (readl(base + EVA_AON_WRAPPER_SPARE) & EVA_AON_XO_BUSY)
			return -EBUSY;
	}

	writel(1, base + EVA_NOC_CPU_FAULT_EN);
	writel(3, base + EVA_NOC_CPU_ERROR_CTL);
	writel(0, base + EVA_WRAPPER_CORE_CONFIG);
	writel(0x99, base + EVA_HFI_AXI4_QOS);
	for (port = 0; port < ARRAY_SIZE(eva_cliffs_qos_ports); port++) {
		u8 __iomem *qos = base + eva_cliffs_qos_ports[port];

		for (entry = 0; entry < ARRAY_SIZE(eva_cliffs_port_qos); entry++)
			writel(eva_cliffs_port_qos[entry].value,
			       qos + eva_cliffs_port_qos[entry].offset);
	}

	/* Enable UBWC encoding and decoding on the two fitted memory ports. */
	writel(1, base + 0x013308);
	writel(1, base + 0x013388);
	writel(1, base + 0x014308);
	writel(1, base + 0x014388);
	writel(3, base + EVA_NOC_CORE_ERROR_CTL);
	writel(1, base + EVA_NOC_CORE_FAULT_EN);
	readl(base + EVA_AON_WRAPPER_SPARE);

	return 0;
}

static void eva_vpu5_finish_locked(struct uke_eva_vpu5 *link, int result)
{
	if (atomic_cmpxchg(&link->result, EVA_HFI_REPLY_PENDING, result) ==
	    EVA_HFI_REPLY_PENDING)
		complete(&link->reply);
}

static void eva_vpu5_finish(struct uke_eva_vpu5 *link, int result)
{
	unsigned long flags;

	spin_lock_irqsave(&link->reply_lock, flags);
	eva_vpu5_finish_locked(link, result);
	spin_unlock_irqrestore(&link->reply_lock, flags);
}

static void eva_vpu5_fault_locked(struct uke_eva_vpu5 *link, int reason)
{
	/* A fault between commands prevents the next transaction from starting. */
	if (!atomic_read(&link->result))
		atomic_set(&link->result, reason);
	else
		eva_vpu5_finish_locked(link, reason);
}

static void eva_vpu5_fault(struct uke_eva_vpu5 *link, int reason)
{
	unsigned long flags;

	spin_lock_irqsave(&link->reply_lock, flags);
	eva_vpu5_fault_locked(link, reason);
	spin_unlock_irqrestore(&link->reply_lock, flags);
}

int uke_eva_vpu5_init(struct uke_eva_vpu5 *link, struct uke_eva_pas *pas,
		      struct uke_eva_dma *queues, struct reset_control *xo,
		      void __iomem *regs, size_t register_bytes,
		      int hfi_irq, int watchdog_irq)
{
	const struct device_node *node;
	u32 preset[2];

	if (!pas->context || !pas->image || !queues->eva || !xo || IS_ERR(xo) ||
	    !regs || register_bytes != SZ_1M ||
	    hfi_irq <= 0 || watchdog_irq <= 0 || hfi_irq == watchdog_irq)
		return -EINVAL;

	node = queues->eva->of_node;
	if (!of_device_is_compatible(node, "qcom,sm7675-eva") ||
	    of_property_count_u32_elems(node, "qcom,reg-presets") != ARRAY_SIZE(preset) ||
	    of_property_read_u32_array(node, "qcom,reg-presets", preset, ARRAY_SIZE(preset)) ||
	    preset[0] != EVA_WRAPPER_CORE_CONFIG || preset[1])
		return -EINVAL;

	link->regs = regs;
	link->xo = xo;
	link->queues = queues;
	link->pas = pas;
	link->hfi_irq = hfi_irq;
	link->watchdog_irq = watchdog_irq;
	link->irqs_armed = false;
	mutex_init(&link->lock);
	spin_lock_init(&link->reply_lock);
	init_completion(&link->reply);
	atomic_set(&link->result, EVA_HFI_REPLY_PENDING);
	atomic_set(&link->watchdog, 0);
	atomic_set(&link->hfi_disabled, 0);
	link->unmasked = false;
	link->attempted = false;
	link->issued = false;
	link->doorbell_sent = false;
	link->session_cookie = 0;
	link->dme_state = UKE_EVA_DME_UNCONFIGURED;
	link->dme_stream = 0;
	link->dme_transaction = 0;
	link->expected = (struct uke_eva_vpu5_expected_reply) { .kind = UKE_EVA_VPU5_SYS_INIT };
	return 0;
}

int uke_eva_vpu5_mask_irqs(struct uke_eva_vpu5 *link, bool masked)
{
	u8 __iomem *base = link->regs;
	u32 wrapper, watchdog;
	int ret;

	mutex_lock(&link->lock);
	if (!masked && link->attempted) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = reset_control_acquire(link->xo);
	if (ret)
		goto unlock;
	if (!masked && !link->unmasked) {
		ret = eva_vpu5_prepare_powered(base);
		if (ret)
			goto release_xo;
	}
	wrapper = readl(base + EVA_HFI_IRQ_MASK);
	watchdog = readl(base + EVA_SS_IRQ_MASK);
	if (masked) {
		wrapper |= EVA_HFI_IRQ_CPU | EVA_HFI_IRQ_FATAL;
		watchdog |= EVA_SS_IRQ_WATCHDOG;
	} else {
		wrapper &= ~(EVA_HFI_IRQ_CPU | EVA_HFI_IRQ_FATAL);
		watchdog &= ~EVA_SS_IRQ_WATCHDOG;
	}
	writel(wrapper, base + EVA_HFI_IRQ_MASK);
	writel(watchdog, base + EVA_SS_IRQ_MASK);
	if (!masked && !link->unmasked)
		writel(7, base + EVA_DEBUG_LPI_CONTROL);
	readl(base + EVA_SS_IRQ_MASK);
	link->unmasked = !masked;
release_xo:
	reset_control_release(link->xo);

unlock:
	mutex_unlock(&link->lock);
	return ret;
}

int uke_eva_vpu5_arm_irqs(struct uke_eva_vpu5 *link)
{
	int ret;

	if (link->irqs_armed || link->unmasked)
		return -EBUSY;
	ret = uke_eva_vpu5_mask_irqs(link, false);
	if (ret)
		return ret;

	link->irqs_armed = true;
	enable_irq(link->hfi_irq);
	enable_irq(link->watchdog_irq);
	return 0;
}

int uke_eva_vpu5_disarm_irqs(struct uke_eva_vpu5 *link)
{
	if (link->irqs_armed) {
		disable_irq(link->watchdog_irq);
		disable_irq(link->hfi_irq);

		/* Synchronous disable drains any handler-owned disable first. */
		if (atomic_xchg(&link->watchdog, 0))
			enable_irq(link->watchdog_irq);
		if (atomic_xchg(&link->hfi_disabled, 0))
			enable_irq(link->hfi_irq);
		link->irqs_armed = false;
	}

	/* XO contention can defer hardware masking. The Linux IRQs stay off. */
	if (link->unmasked)
		return uke_eva_vpu5_mask_irqs(link, true);
	return 0;
}

static int eva_vpu5_ctrl_init(struct uke_eva_vpu5 *link)
{
	u8 __iomem *base = link->regs;
	u32 status;
	int ret;

	writel(1, base + EVA_HFI_CTRL_INIT);
	ret = readl_poll_timeout(base + EVA_HFI_CTRL_STATUS, status,
				 (status & EVA_HFI_CTRL_READY) ||
				 (status & EVA_HFI_CTRL_ERROR) == EVA_HFI_CTRL_BAD_UC ||
				 atomic_read(&link->watchdog),
				 100, EVA_HFI_CTRL_TIMEOUT_US);
	link->ctrl_status = status;
	if (ret)
		return ret;
	if (atomic_read(&link->watchdog))
		return -ETIMEDOUT;
	if ((status & EVA_HFI_CTRL_ERROR) == EVA_HFI_CTRL_BAD_UC)
		return -EPROTO;
	writel(1, base + EVA_HFI_H2X_ENABLE);
	writel(0, base + EVA_HFI_X2RPMH);
	return 0;
}

static bool eva_vpu5_engine_running(u8 __iomem *base)
{
	return (readl(base + EVA_CC_ENGINE_GDSC) & EVA_CC_GDSC_ON) &&
	       !(readl(base + EVA_CC_ENGINE_CBCR) & EVA_CC_CBCR_OFF);
}

static int eva_vpu5_cpu_noc_lpi(u8 __iomem *base)
{
	unsigned int i;
	u32 status;

	if (!eva_vpu5_engine_running(base))
		return -EHOSTDOWN;
	if (readl(base + EVA_AON_WRAPPER_SPARE) & EVA_AON_XO_BUSY)
		return -EBUSY;

	writel(1, base + EVA_CPU_NOC_LPI_CONTROL);
	for (i = 0; ; i++) {
		status = readl(base + EVA_CPU_NOC_LPI_STATUS);
		if (!(status & EVA_CPU_NOC_QDENY) &&
		    (!(status & EVA_CPU_NOC_QACTIVE) || (status & EVA_CPU_NOC_QACCEPT)))
			return 0;
		if (i == EVA_CPU_NOC_ATTEMPTS) {
			pr_err_ratelimited("uke-eva: CPU NoC LPI timed out, status=%#x\n",
					   status);
			return -ETIMEDOUT;
		}
		writel(0, base + EVA_CPU_NOC_LPI_CONTROL);
		usleep_range(10, 20);
		writel(1, base + EVA_CPU_NOC_LPI_CONTROL);
		usleep_range(1000, 1200);
	}
}

int uke_eva_vpu5_quiesce_cpu(struct uke_eva_vpu5 *link)
{
	int ret;

	mutex_lock(&link->lock);
	if (link->irqs_armed || link->unmasked ||
	    (link->pas->phase != UKE_EVA_PAS_ATTEMPTED &&
	     link->pas->phase != UKE_EVA_PAS_AUTHENTICATED &&
	     link->pas->phase != UKE_EVA_PAS_STOPPED)) {
		ret = -EBUSY;
		goto unlock;
	}

	ret = reset_control_acquire(link->xo);
	if (ret)
		goto unlock;
	ret = eva_vpu5_cpu_noc_lpi(link->regs);
	reset_control_release(link->xo);

unlock:
	mutex_unlock(&link->lock);
	return ret;
}

static int eva_vpu5_dma_idle(u8 __iomem *base)
{
	u32 power;

	if (!eva_vpu5_engine_running(base))
		return -EHOSTDOWN;

	power = readl(base + EVA_CC_CORE_GDSC);
	if (power & EVA_CC_GDSC_ON) {
		if (power & EVA_CC_GDSC_HW_CTRL)
			return -EBUSY;
		if ((readl(base + EVA_CC_CORE_CBCR) & EVA_CC_CBCR_OFF) ||
		    readl(base + EVA_WRAPPER_CORE_CONFIG))
			return -EHOSTDOWN;
		if (!(readl(base + EVA_SS_IDLE_STATUS) & EVA_SS_DMA_IDLE))
			return -EBUSY;
	}

	/* Accessible through the engine even when MVS1 has collapsed. */
	if (readl(base + EVA_NOC_RESET_ACK))
		return -EBUSY;
	return 0;
}

int uke_eva_vpu5_prepare_engine_stop(struct uke_eva_vpu5 *link)
{
	u8 __iomem *base = link->regs;
	u32 status;
	int ret;

	if (!eva_vpu5_engine_running(base))
		return -EHOSTDOWN;
	if (readl(base + EVA_AON_WRAPPER_SPARE) & EVA_AON_XO_BUSY)
		return -EBUSY;

	writel(3, base + EVA_HFI_X2RPMH);
	ret = eva_vpu5_cpu_noc_lpi(base);
	if (ret)
		return ret;

	writel(0, base + EVA_DEBUG_LPI_CONTROL);
	ret = readl_poll_timeout(base + EVA_DEBUG_LPI_STATUS, status, !status,
				 50, EVA_DEBUG_LPI_TIMEOUT_US);
	if (ret)
		return ret;

	writel(3, base + EVA_AXI_CLOCK_CONFIG);
	writel(1, base + EVA_PDXFIFO_RESET);
	writel(0, base + EVA_PDXFIFO_RESET);
	writel(0, base + EVA_AXI_CLOCK_CONFIG);
	readl(base + EVA_AXI_CLOCK_CONFIG);
	return 0;
}

int uke_eva_vpu5_retire(struct uke_eva_vpu5 *link)
{
	int ret;

	mutex_lock(&link->lock);
	if (link->irqs_armed || link->unmasked ||
	    link->pas->phase != UKE_EVA_PAS_STOPPED) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = reset_control_acquire(link->xo);
	if (ret)
		goto unlock;
	ret = eva_vpu5_dma_idle(link->regs);
	reset_control_release(link->xo);
	if (!ret)
		ret = uke_eva_pas_retire(link->pas, true);

unlock:
	mutex_unlock(&link->lock);
	return ret;
}

static int eva_vpu5_issue(struct uke_eva_vpu5 *link, const u8 *packet,
			  size_t packet_bytes, const struct uke_eva_vpu5_expected_reply *expected)
{
	u8 __iomem *base = link->regs;
	unsigned long flags;
	bool notify;
	int ret;

	/* A refused XO lease leaves the producer index untouched. */
	ret = reset_control_acquire(link->xo);
	if (ret)
		return ret;
	spin_lock_irqsave(&link->reply_lock, flags);
	if (atomic_read(&link->watchdog)) {
		ret = -ETIMEDOUT;
		goto unlock;
	}
	if (expected) {
		link->expected = *expected;
		reinit_completion(&link->reply);
		atomic_set(&link->result, EVA_HFI_REPLY_PENDING);
		link->issued = false;
	}
	ret = uke_eva_hfi_enqueue(link->queues->host, UKE_EVA_HOST_BYTES,
				  packet, packet_bytes, &notify);
	if (!ret) {
		link->issued = true;
		if (notify) {
			writel(1, base + EVA_HFI_DOORBELL);
			readl(base + EVA_HFI_IRQ_MASK);
			link->doorbell_sent = true;
		}
	}
	if (expected && ret)
		eva_vpu5_finish_locked(link, ret);

unlock:
	spin_unlock_irqrestore(&link->reply_lock, flags);
	reset_control_release(link->xo);
	return ret;
}

static int eva_vpu5_wait(struct uke_eva_vpu5 *link)
{
	if (!wait_for_completion_timeout(&link->reply,
					  msecs_to_jiffies(EVA_HFI_REPLY_TIMEOUT_MS)))
		eva_vpu5_finish(link, -ETIMEDOUT);
	if (atomic_read(&link->watchdog))
		return -ETIMEDOUT;
	return atomic_read(&link->result);
}

static void eva_vpu5_report_sys_init(struct uke_eva_vpu5 *link, int result)
{
	const u8 *header = link->queues->host + UKE_EVA_TABLE_HEADER_BYTES;
	u32 reader[UKE_EVA_QUEUE_COUNT], writer[UKE_EVA_QUEUE_COUNT];
	u32 command_request;
	unsigned int i;

	dma_rmb();
	command_request = uke_eva_hfi_load_shared(header + UKE_EVA_RX_REQUEST_OFFSET);
	for (i = 0; i < UKE_EVA_QUEUE_COUNT; i++) {
		reader[i] = uke_eva_hfi_load_shared(header + UKE_EVA_READ_INDEX_OFFSET);
		writer[i] = uke_eva_hfi_load_shared(header + UKE_EVA_WRITE_INDEX_OFFSET);
		header += UKE_EVA_QUEUE_HEADER_BYTES;
	}
	dev_err_ratelimited(link->queues->eva,
			    "SYS_INIT failed (%d), ctrl=%#x doorbell=%u request=%u cmd=%u/%u msg=%u/%u dbg=%u/%u (read/write)\n",
			    result, link->ctrl_status, link->doorbell_sent, command_request,
			    reader[0], writer[0], reader[1], writer[1], reader[2], writer[2]);
}

int uke_eva_vpu5_start(struct uke_eva_vpu5 *link, u64 cookie)
{
	u8 packet[12];
	int ret;

	mutex_lock(&link->lock);
	if (link->attempted) {
		ret = -EBUSY;
		goto unlock;
	}
	if (!link->irqs_armed || !link->unmasked ||
	    atomic_read(&link->result) != EVA_HFI_REPLY_PENDING) {
		ret = -EHOSTDOWN;
		goto unlock;
	}
	link->attempted = true;
	ret = uke_eva_pas_start(link->pas, link->queues, link->regs, SZ_1M, cookie);
	if (ret)
		goto unlock;
	if (link->pas->phase != UKE_EVA_PAS_AUTHENTICATED ||
	    !link->queues->firmware_visible || !link->queues->host) {
		ret = -EIO;
		goto unlock;
	}
	if (atomic_read(&link->watchdog)) {
		ret = -ETIMEDOUT;
		goto unlock;
	}
	ret = eva_vpu5_ctrl_init(link);
	if (!ret) {
		uke_eva_hfi_sys_init(packet);
		ret = eva_vpu5_issue(link, packet, sizeof(packet), NULL);
	}
	if (ret)
		eva_vpu5_report_sys_init(link, ret);

unlock:
	mutex_unlock(&link->lock);
	if (ret)
		return ret;

	ret = eva_vpu5_wait(link);
	if (ret)
		eva_vpu5_report_sys_init(link, ret);
	return ret;
}

/* The owner serializes the exchange against disarm and terminal PAS stop. */
static int eva_vpu5_exchange(struct uke_eva_vpu5 *link, const u8 *packet, size_t bytes,
			    const struct uke_eva_vpu5_expected_reply *expected)
{
	int ret;

	mutex_lock(&link->lock);
	if (!link->irqs_armed || !link->unmasked || !link->queues->firmware_visible) {
		ret = -EHOSTDOWN;
	} else {
		ret = atomic_read(&link->result);
		if (!ret)
			ret = eva_vpu5_issue(link, packet, bytes, expected);
		else if (ret == EVA_HFI_REPLY_PENDING)
			ret = -EBUSY;
	}
	mutex_unlock(&link->lock);
	return ret ?: eva_vpu5_wait(link);
}

static int eva_vpu5_session_exchange(struct uke_eva_vpu5 *link, u32 cookie,
				     enum uke_eva_hfi_session_transition step,
				     dma_addr_t arp_iova)
{
	const struct uke_eva_vpu5_expected_reply expected = {
		.kind = UKE_EVA_VPU5_SESSION, .step = step, .session = cookie,
	};
	u8 packet[UKE_EVA_SESSION_COMMAND_MAX_BYTES];
	int bytes, ret;

	bytes = uke_eva_hfi_session_packet(packet, sizeof(packet), step, cookie, arp_iova);
	if (bytes < 0)
		return bytes;
	ret = eva_vpu5_exchange(link, packet, bytes, &expected);
	if (ret)
		dev_err(link->queues->eva, "EVA session transition %u failed: %d\n", step, ret);
	return ret;
}

int uke_eva_vpu5_open_session(struct uke_eva_vpu5 *link, u32 cookie)
{
	int ret;

	if (!cookie)
		return -EINVAL;
	if (link->session_cookie)
		return -EBUSY;
	ret = uke_eva_dma_prepare_arp(link->queues);
	if (ret)
		return ret;
	ret = eva_vpu5_session_exchange(link, cookie, UKE_EVA_SESSION_OPEN, 0);
	if (!ret)
		ret = eva_vpu5_session_exchange(link, cookie, UKE_EVA_SESSION_SET_ARP,
					       link->queues->arp_iova);
	if (!ret)
		link->session_cookie = cookie;
	return ret;
}

int uke_eva_vpu5_close_session(struct uke_eva_vpu5 *link)
{
	u32 cookie = link->session_cookie;
	int ret;

	if (!cookie)
		return -ENOTCONN;
	if (link->dme_state == UKE_EVA_DME_RUNNING)
		return -EBUSY;

	ret = eva_vpu5_session_exchange(link, cookie, UKE_EVA_SESSION_RELEASE_ARP, 0);
	if (!ret)
		ret = eva_vpu5_session_exchange(link, cookie, UKE_EVA_SESSION_END, 0);
	if (!ret)
		link->session_cookie = 0;
	return ret;
}

int uke_eva_vpu5_test_session(struct uke_eva_vpu5 *link, u32 cookie)
{
	int ret;

	ret = uke_eva_vpu5_open_session(link, cookie);
	return ret ?: uke_eva_vpu5_close_session(link);
}

int uke_eva_vpu5_configure_dme(struct uke_eva_vpu5 *link, u8 *config, size_t bytes)
{
	const u32 register_transaction = 2;
	struct uke_eva_vpu5_expected_reply expected = {
		.kind = UKE_EVA_VPU5_DME_CONTROL, .session = link->session_cookie,
		.message = UKE_EVA_MSG_DME_CONFIG, .transaction = 1,
	};
	struct uke_eva_dme_buffer buffers[UKE_EVA_DME_PERSIST_COUNT];
	u8 packet[UKE_EVA_DME_PERSIST_PACKET_BYTES];
	int packet_bytes, ret;

	if (!expected.session)
		return -ENOTCONN;
	if (!config || bytes != UKE_EVA_DME_CONFIG_BYTES ||
	    uke_eva_hfi_get(config + 8) != expected.session)
		return -EINVAL;
	if (link->dme_state != UKE_EVA_DME_UNCONFIGURED)
		return -EBUSY;
	if (uke_eva_hfi_get(config + 0x28) == U32_MAX)
		return -EINVAL;
	ret = atomic_read(&link->result);
	if (ret)
		return ret;

	ret = uke_eva_dma_prepare_dme_persist(link->queues, config, bytes, buffers);
	if (ret)
		return ret;
	packet_bytes = uke_eva_hfi_dme_persist_packet(packet, sizeof(packet), expected.session,
						      register_transaction, buffers);
	if (packet_bytes < 0)
		return packet_bytes;

	/* The fitted userspace waits for the operation-config reply. */
	uke_eva_hfi_put(config + 12, expected.transaction);
	ret = eva_vpu5_exchange(link, config, bytes, &expected);
	if (ret) {
		dev_err(link->queues->eva, "EVA DME configuration failed: %d\n", ret);
		return ret;
	}

	expected.message = UKE_EVA_MSG_DME_SET_PERSIST;
	expected.transaction = register_transaction;
	ret = eva_vpu5_exchange(link, packet, packet_bytes, &expected);
	if (ret) {
		dev_err(link->queues->eva, "EVA DME persistent registration failed: %d\n", ret);
		return ret;
	}
	link->dme_stream = uke_eva_hfi_get(config + 0x28);
	link->dme_state = UKE_EVA_DME_CONFIGURED;
	return 0;
}

int uke_eva_vpu5_start_dme(struct uke_eva_vpu5 *link)
{
	int ret;

	if (link->dme_state != UKE_EVA_DME_CONFIGURED)
		return -EINVAL;
	ret = eva_vpu5_session_exchange(link, link->session_cookie, UKE_EVA_SESSION_START, 0);
	if (!ret)
		link->dme_state = UKE_EVA_DME_RUNNING;
	return ret;
}

int uke_eva_vpu5_submit_dme(struct uke_eva_vpu5 *link,
			   const struct uke_eva_dme_buffer buffers[UKE_EVA_DME_BUFFER_COUNT])
{
	struct uke_eva_vpu5_expected_reply expected = { .kind = UKE_EVA_VPU5_DME_FRAME };
	struct uke_eva_dme_frame frame = { };
	u8 packet[UKE_EVA_DME_FRAME_BYTES];
	int bytes, ret;

	if (link->dme_state != UKE_EVA_DME_RUNNING)
		return -EHOSTDOWN;
	if (!buffers)
		return -EINVAL;
	if (link->dme_transaction >= UKE_EVA_HFI_KERNEL_FENCE_BIT - 1)
		return -EOVERFLOW;

	frame.session = link->session_cookie;
	frame.stream = link->dme_stream;
	frame.transaction = link->dme_transaction + 1;
	memcpy(frame.buffers, buffers, sizeof(frame.buffers));
	bytes = uke_eva_hfi_dme_frame_packet(packet, sizeof(packet), &frame);
	if (bytes < 0)
		return bytes;

	link->dme_transaction = frame.transaction;
	expected.session = frame.session;
	expected.transaction = frame.transaction;
	ret = eva_vpu5_exchange(link, packet, bytes, &expected);
	/* The caller may read coherent statistics only after this completion. */
	if (!ret)
		dma_rmb();
	return ret;
}

int uke_eva_vpu5_stop_dme(struct uke_eva_vpu5 *link)
{
	int ret;

	if (link->dme_state != UKE_EVA_DME_RUNNING)
		return -EINVAL;
	ret = eva_vpu5_session_exchange(link, link->session_cookie, UKE_EVA_SESSION_STOP, 0);
	if (!ret)
		link->dme_state = UKE_EVA_DME_STOPPED;
	return ret;
}

static int eva_vpu5_reply_result(struct uke_eva_vpu5 *link, size_t bytes)
{
	const struct uke_eva_vpu5_expected_reply *expected = &link->expected;

	switch (expected->kind) {
	case UKE_EVA_VPU5_SYS_INIT:
		return uke_eva_hfi_sys_init_result(link->message, bytes);
	case UKE_EVA_VPU5_SESSION:
		return uke_eva_hfi_session_result(link->message, bytes, expected->step,
						  expected->session);
	case UKE_EVA_VPU5_DME_CONTROL:
		return uke_eva_hfi_dme_control_result(link->message, bytes, expected->message,
						      expected->session, expected->transaction);
	case UKE_EVA_VPU5_DME_FRAME:
		return uke_eva_hfi_dme_frame_result(link->message, bytes, expected->session,
						    expected->transaction);
	}
	return -EPROTO;
}

static int eva_vpu5_receive(struct uke_eva_vpu5 *link)
{
	const u32 words = UKE_EVA_QUEUE_BYTES / 4;
	u8 __iomem *base = link->regs;
	u8 *host = link->queues->host;
	u8 *header = host + UKE_EVA_TABLE_HEADER_BYTES + UKE_EVA_QUEUE_HEADER_BYTES;
	u8 *ring = host + UKE_EVA_TABLE_BYTES + UKE_EVA_QUEUE_BYTES;
	u32 reader, writer, next;
	int bytes;

	if (uke_eva_hfi_get(header + 12) != words)
		return -EPROTO;
	reader = uke_eva_hfi_load_shared(header + UKE_EVA_READ_INDEX_OFFSET);
	writer = uke_eva_hfi_load_shared(header + UKE_EVA_WRITE_INDEX_OFFSET);
	if (reader >= words || writer >= words)
		return -EPROTO;
	if (reader == writer) {
		uke_eva_hfi_store_shared(header + UKE_EVA_RX_REQUEST_OFFSET, 1);
		dma_mb();
		writer = uke_eva_hfi_load_shared(header + UKE_EVA_WRITE_INDEX_OFFSET);
		if (reader == writer)
			return -ENODATA;
	}

	uke_eva_hfi_store_shared(header + UKE_EVA_RX_REQUEST_OFFSET, 0);
	dma_rmb();
	bytes = uke_eva_hfi_read_message(ring, UKE_EVA_QUEUE_BYTES, reader, writer,
					 link->message, sizeof(link->message), &next);
	if (bytes < 0)
		return bytes;

	dma_mb();
	uke_eva_hfi_store_shared(header + UKE_EVA_READ_INDEX_OFFSET, next);
	dma_mb();
	if (uke_eva_hfi_load_shared(header + UKE_EVA_TX_REQUEST_OFFSET) == 1)
		writel(1, base + EVA_HFI_DOORBELL);
	return bytes;
}

static void eva_vpu5_drain_reply(struct uke_eva_vpu5 *link)
{
	int previous = atomic_read(&link->result);
	bool waiting = link->issued && previous == EVA_HFI_REPLY_PENDING;
	u32 session = 0;
	int result = EVA_HFI_REPLY_PENDING;
	unsigned int count;
	int bytes;

	/* The last issued command identifies the session between replies.
	 * The owner only publishes session_cookie after ARP registration.
	 */
	if (waiting || (!previous && link->issued &&
			(link->expected.kind != UKE_EVA_VPU5_SESSION ||
			 link->expected.step != UKE_EVA_SESSION_END)))
		session = link->expected.session;

	for (count = 0; count < EVA_HFI_MSG_BUDGET; count++) {
		bytes = eva_vpu5_receive(link);
		if (bytes == -ENODATA)
			break;
		if (bytes < 0) {
			eva_vpu5_fault(link, bytes);
			return;
		}
		/* A fatal notification can follow a reply in the same IRQ. */
		if (uke_eva_hfi_get(link->message + 4) == UKE_EVA_MSG_EVENT_NOTIFY) {
			int ret = uke_eva_hfi_event_result(link->message, bytes, session);

			if (ret == -ESTALE || ret == -ENOMSG)
				continue;
			if (ret == -EREMOTEIO)
				dev_err_ratelimited(link->queues->eva,
						    "EVA HFI event %#x code %#x\n",
						    uke_eva_hfi_get(link->message + 12),
						    uke_eva_hfi_get(link->message + 16));
			eva_vpu5_fault(link, ret);
			return;
		}
		if (!waiting || result != EVA_HFI_REPLY_PENDING)
			continue;
		result = eva_vpu5_reply_result(link, bytes);
		if (result == -ENOMSG || result == -ESTALE)
			result = EVA_HFI_REPLY_PENDING;
	}
	/* Drain to empty so the next transaction can receive a fresh doorbell. */
	if (count == EVA_HFI_MSG_BUDGET)
		eva_vpu5_fault(link, -EOVERFLOW);
	else if (waiting && result != EVA_HFI_REPLY_PENDING)
		eva_vpu5_finish(link, result);
}

irqreturn_t uke_eva_vpu5_hfi_thread(int irq, void *data)
{
	struct uke_eva_vpu5 *link = data;
	u8 __iomem *base = link->regs;
	u32 status;
	int ret;

	mutex_lock(&link->lock);
	if (!link->unmasked)
		goto unlock;
	ret = reset_control_acquire(link->xo);
	if (ret) {
		/* The level line cannot be acknowledged while Iris owns XO. */
		if (!atomic_xchg(&link->hfi_disabled, 1))
			disable_irq_nosync(irq);
		eva_vpu5_fault(link, ret);
		goto unlock;
	}
	status = readl(base + EVA_HFI_IRQ_STATUS);
	writel(1, base + EVA_HFI_IRQ_ACK);
	if (status & EVA_HFI_IRQ_WATCHDOG)
		eva_vpu5_fault(link, -ETIMEDOUT);
	else if (status & EVA_HFI_IRQ_FATAL)
		eva_vpu5_fault(link, -EIO);
	else if ((status & EVA_HFI_IRQ_CPU) && link->issued &&
		 link->queues->firmware_visible)
		eva_vpu5_drain_reply(link);
	/* Complete the posted acknowledgements before giving up the XO lease. */
	readl(base + EVA_HFI_IRQ_MASK);
	reset_control_release(link->xo);

unlock:
	mutex_unlock(&link->lock);
	return IRQ_HANDLED;
}

irqreturn_t uke_eva_vpu5_watchdog(int irq, void *data)
{
	struct uke_eva_vpu5 *link = data;
	unsigned long flags;
	bool disable;

	/* The separate fitted watchdog line has no proven MMIO ACK. */
	spin_lock_irqsave(&link->reply_lock, flags);
	disable = !atomic_xchg(&link->watchdog, 1);
	eva_vpu5_fault_locked(link, -ETIMEDOUT);
	spin_unlock_irqrestore(&link->reply_lock, flags);
	if (disable)
		disable_irq_nosync(irq);
	return IRQ_HANDLED;
}
