// SPDX-License-Identifier: GPL-2.0-only
/* Simulate the IRQ and DMA boundary. No devices or firmware are used. */
#include <assert.h>
#include <stdio.h>
#include "uke-eva-hfi.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int atomic_t;
typedef int spinlock_t;
typedef int irqreturn_t;
struct completion { int count; };
struct mutex { int held; };
struct uke_eva_dma { u8 *host; bool firmware_visible; };
#define __iomem
#define BIT(n) (1U << (n))
#define IRQ_HANDLED 1
#define atomic_read(x) (*(x))
#define atomic_set(x, n) (*(x) = (n))
#define atomic_xchg(x, n) __atomic_exchange_n(x, n, __ATOMIC_RELAXED)
#define complete(x) (++(x)->count)
#define spin_lock_irqsave(l, f) do { (f) = 0; assert(!(*(l))++); } while (0)
#define spin_unlock_irqrestore(l, f) do { assert(!(f) && !--(*(l))); } while (0)
#define mutex_lock(l) assert(!(l)->held++)
#define mutex_unlock(l) assert(!--(l)->held)
#define dma_mb() ((void)0)
#define dma_rmb() ((void)0)
#define readl(addr) uke_eva_hfi_get(addr)
#define writel(val, addr) uke_eva_hfi_put(addr, val)
#define reset_control_acquire(x) 0
#define reset_control_release(x) ((void)0)
#define disable_irq_nosync(irq) assert((irq) < 0)
#define dev_err_ratelimited(dev, fmt, ...) record_error(__VA_ARGS__)

static u32 reported_event, reported_code;

static void record_error(u32 event, u32 code)
{
	reported_event = event;
	reported_code = code;
}

static int atomic_cmpxchg(int *value, int old, int replacement)
{
	int seen = *value;

	if (seen == old)
		*value = replacement;
	return seen;
}

#include "eva-under-test.h"

static u8 registers[1024 * 1024], host[UKE_EVA_HOST_BYTES];
static struct uke_eva_dma queues = { .host = host };
static struct uke_eva_vpu5 link;
static u8 *header = host + UKE_EVA_TABLE_HEADER_BYTES + UKE_EVA_QUEUE_HEADER_BYTES;
static u8 *ring = host + UKE_EVA_TABLE_BYTES + UKE_EVA_QUEUE_BYTES;
static const u32 words = UKE_EVA_QUEUE_BYTES / 4;

static void prepare(u32 offset)
{
	link = (struct uke_eva_vpu5) {
		.regs = registers, .unmasked = true, .issued = true, .queues = &queues,
		.result = EVA_HFI_REPLY_PENDING,
		.expected = { .kind = UKE_EVA_VPU5_SESSION, .session = 3,
			      .step = UKE_EVA_SESSION_OPEN },
	};
	queues.firmware_visible = true;
	reported_event = reported_code = 0;
	uke_eva_hfi_put(header + 12, words);
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, offset);
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, offset);
	uke_eva_hfi_put(header + UKE_EVA_RX_REQUEST_OFFSET, 0);
	uke_eva_hfi_put(registers + EVA_HFI_IRQ_STATUS, EVA_HFI_IRQ_CPU);
}

static void send_packet(u32 bytes, u32 type, u32 session, u32 event, u32 code)
{
	u32 packet[8] = { bytes, type, session, event, code };
	u32 index = uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET);

	assert(bytes <= sizeof(packet));
	for (u32 n = 0; n < bytes / 4; ++n) {
		uke_eva_hfi_put(ring + index * 4, packet[n]);
		index = (index + 1) % words;
	}
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, index);
}

static void deliver(int result, int count)
{
	assert(uke_eva_vpu5_hfi_thread(1, &link) == IRQ_HANDLED);
	assert(link.result == result);
	assert(link.reply.count == count && !link.lock.held && !link.reply_lock);
}

static void verify_open(u32 start)
{
	prepare(start);
	send_packet(28, 0x21001, 0, 1, 1);
	deliver(-EREMOTEIO, 1);
	assert(reported_event == 1 && reported_code == 1);

	prepare(start);
	send_packet(24, 0x20006, 3, 0, 0);
	send_packet(28, 0x21001, 3, 2, 0x1001);
	deliver(-EREMOTEIO, 1);
	assert(reported_event == 2 && reported_code == 0x1001);

	prepare(start);
	send_packet(28, 0x21001, 4, 2, 1);
	send_packet(28, 0x21001, 3, 2, 0x1012);
	send_packet(28, 0x21001, 3, 2, 0x1013);
	send_packet(32, 0x21001, 3, 99, 1);
	deliver(EVA_HFI_REPLY_PENDING, 0);
	assert(!reported_event && !reported_code);
	assert(uke_eva_hfi_get(header + UKE_EVA_RX_REQUEST_OFFSET) == 1);
	send_packet(24, 0x20006, 3, 0, 0);
	deliver(0, 1);

	/* Idle messages must consume their ring space without completing again. */
	send_packet(28, 0x21001, 4, 2, 1);
	deliver(0, 1);
	assert(uke_eva_hfi_get(header + UKE_EVA_READ_INDEX_OFFSET) ==
	       uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET));
	assert(uke_eva_hfi_get(header + UKE_EVA_RX_REQUEST_OFFSET) == 1);
	send_packet(28, 0x21001, 0, 1, 1);
	deliver(-EREMOTEIO, 1);
}

int main(void)
{
	for (u32 i = 1; i <= 32; ++i)
		verify_open(words - i);
	for (u32 n = 8; n < 28; n += 4) {
		prepare(0);
		send_packet(n, 0x21001, 0, 1, 1);
		deliver(-EPROTO, 1);
		assert(!reported_event && !reported_code);
	}
	for (int kind = UKE_EVA_VPU5_SYS_INIT; kind <= UKE_EVA_VPU5_DME_FRAME; ++kind) {
		prepare(0);
		link.expected.kind = kind;
		if (kind == UKE_EVA_VPU5_SYS_INIT)
			link.expected.session = 0;
		send_packet(28, 0x21001, 3, 2, 1);
		if (kind == UKE_EVA_VPU5_SYS_INIT) {
			deliver(EVA_HFI_REPLY_PENDING, 0);
			send_packet(28, 0x21001, 0, 1, 1);
		}
		deliver(-EREMOTEIO, 1);
	}
	prepare(0);
	queues.firmware_visible = false;
	send_packet(28, 0x21001, 0, 1, 1);
	deliver(EVA_HFI_REPLY_PENDING, 0);
	assert(uke_eva_hfi_get(header + UKE_EVA_READ_INDEX_OFFSET) == 0);
	prepare(0);
	link.issued = false;
	send_packet(28, 0x21001, 0, 1, 1);
	deliver(EVA_HFI_REPLY_PENDING, 0);
	assert(uke_eva_hfi_get(header + UKE_EVA_READ_INDEX_OFFSET) == 0);
	prepare(0);
	link.result = -ETIMEDOUT;
	send_packet(28, 0x21001, 0, 1, 1);
	deliver(-ETIMEDOUT, 0);
	prepare(0);
	send_packet(28, 0x21001, 0, 1, 1);
	uke_eva_hfi_put(registers + EVA_HFI_IRQ_STATUS, EVA_HFI_IRQ_CPU | EVA_HFI_IRQ_WATCHDOG);
	deliver(-ETIMEDOUT, 1);
	assert(!reported_event && !reported_code);
	prepare(0);
	for (int n = 0; n < EVA_HFI_MSG_BUDGET; ++n)
		send_packet(28, 0x21001, 4, 2, 1);
	deliver(-EOVERFLOW, 1);
	puts("PASS EVA IRQ events at 32 ring offsets, idle rearm, session and system errors");
	return 0;
}
