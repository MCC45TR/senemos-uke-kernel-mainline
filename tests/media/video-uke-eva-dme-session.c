/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>

#include "mock.h"
#include "uke-eva-dma.h"
#include "dme-reply-types.inc"

struct uke_eva_vpu5 {
	struct uke_eva_dma *queues;
	bool lock, reply_lock;
	struct { unsigned int count; } reply;
	int result;
	bool irqs_armed, unmasked;
	u32 session_cookie;
	struct uke_eva_vpu5_expected_reply expected;
	u8 message[48];
};

#define spin_lock_irqsave(lock, flags) do { assert(!*(lock)); *(lock) = true; (flags) = 1; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { assert(*(lock) && (flags) == 1); *(lock) = false; } while (0)
#define atomic_read(value) (*(value))
#define atomic_set(value, next) (*(value) = (next))
#define complete(reply) ((reply)->count++)
#define mutex_lock(lock) do { assert(!*(lock)); *(lock) = true; } while (0)
#define mutex_unlock(lock) do { assert(*(lock)); *(lock) = false; } while (0)
#define dev_err(dev, format, ...) assert(dev)

static int atomic_cmpxchg(int *value, int expected, int next)
{
	int old = *value;

	if (old == expected)
		*value = next;
	return old;
}

static const u32 cookie = 0x564321ab;
static struct device eva;
static u8 memory;
static u32 commands[8], failed_command, omitted_reply, rejected_reply;
static u8 replies[4][48];
static unsigned int issued, waits, prepared, received, reply_count;

int uke_eva_dma_prepare_arp(struct uke_eva_dma *queues)
{
	assert(queues->firmware_visible && !queues->arp);
	queues->arp = &memory;
	queues->arp_iova = 0x4b000000;
	return 0;
}

int uke_eva_dma_prepare_dme_persist(struct uke_eva_dma *queues, const u8 *config,
				   size_t bytes, struct uke_eva_dme_buffer buffers[2])
{
	assert(queues->firmware_visible && queues->arp && uke_eva_hfi_get(config + 8) == cookie);
	assert(bytes == 1024);
	if (queues->dme_persist[0].cpu)
		return -EBUSY;
	prepared++;
	queues->dme_persist[0].cpu = &memory;
	buffers[0] = (struct uke_eva_dme_buffer) { 0x4c000000, 4096 };
	buffers[1] = (struct uke_eva_dme_buffer) { 0x4d000000, 237568 };
	return 0;
}

static int eva_vpu5_receive(struct uke_eva_vpu5 *link)
{
	if (received == reply_count)
		return -ENODATA;
	memcpy(link->message, replies[received++], sizeof(link->message));
	return uke_eva_hfi_get(link->message);
}

#include "arp-reply-production.inc"

static void init_reply(u8 *reply, u32 type, u32 session, u32 transaction, int error)
{
	memset(reply, 0, 48);
	uke_eva_hfi_put(reply, type == 0x20007 ? 16 : 48);
	uke_eva_hfi_put(reply + 4, type);
	uke_eva_hfi_put(reply + 8, session);
	uke_eva_hfi_put(reply + 12, error);
	uke_eva_hfi_put(reply + 16, transaction);
}

static void prepare_control_reply(const struct uke_eva_vpu5_expected_reply *expected,
				   u32 command, u32 reply, u32 transaction)
{
	assert(expected->kind == UKE_EVA_VPU5_DME_CONTROL && expected->transaction == transaction);
	assert(expected->message == reply);
	init_reply(replies[0], reply, cookie + 1, transaction, 6);
	init_reply(replies[1], reply, cookie, transaction + 1, 5);
	init_reply(replies[2], reply == 0x04021030 ? 0x04021034 : 0x04021030,
		   cookie, transaction, 4);
	init_reply(replies[3], reply, cookie, transaction, command == rejected_reply);
	reply_count = command == omitted_reply ? 3 : 4;
}

static int eva_vpu5_issue(struct uke_eva_vpu5 *link, const u8 *packet, size_t bytes,
			  const struct uke_eva_vpu5_expected_reply *expected)
{
	const u32 type = uke_eva_hfi_get(packet + 4);
	u32 reply_type;

	assert(link->lock && bytes == uke_eva_hfi_get(packet));
	assert(issued < 8 && uke_eva_hfi_get(packet + 8) == cookie);
	commands[issued++] = type;
	if (type == failed_command)
		return -EAGAIN;
	assert(expected && expected->session == cookie);
	link->expected = *expected;
	link->result = EVA_HFI_REPLY_PENDING;
	received = 0;
	reply_count = 1;
	switch (type) {
	case 0x10007:
		reply_type = 0x20006;
		break;
	case 0x04011001:
		reply_type = 0x04021001;
		break;
	case 0x04011002:
		reply_type = 0x04021002;
		break;
	case 0x10008:
		reply_type = 0x20007;
		break;
	case 0x04011040:
		assert(bytes == 1024 && prepared == 1 && uke_eva_hfi_get(packet + 12) == 1);
		prepare_control_reply(expected, type, 0x04021030, 1);
		return 0;
	case 0x0401104d:
		assert(uke_eva_hfi_get(packet + 12) == 2);
		assert(bytes == 176 && uke_eva_hfi_get(packet + 44) == 0x4c000000);
		assert(uke_eva_hfi_get(packet + 88) == 0x4d000000);
		prepare_control_reply(expected, type, 0x04021034, 2);
		return 0;
	default:
		assert(0);
		return -EINVAL;
	}
	assert(expected->kind == UKE_EVA_VPU5_SESSION);
	init_reply(replies[0], reply_type, cookie, 0, 0);
	return 0;
}

static int eva_vpu5_wait(struct uke_eva_vpu5 *link)
{
	assert(!link->lock && link->result == EVA_HFI_REPLY_PENDING);
	waits++;
	eva_vpu5_drain_reply(link);
	assert(received == reply_count);
	if (link->result == EVA_HFI_REPLY_PENDING)
		eva_vpu5_fault(link, -ETIMEDOUT);
	return link->result;
}

#include "dme-session-exchange.inc"

static void check_dme(u32 failed, u32 omit, u32 reject, int result, unsigned int expected_waits)
{
	struct uke_eva_dma queues = { .eva = &eva, .firmware_visible = true };
	struct uke_eva_vpu5 link = { .queues = &queues, .irqs_armed = true, .unmasked = true };
	u8 config[1024] = { };

	memset(commands, 0, sizeof(commands));
	issued = waits = prepared = 0;
	failed_command = failed;
	omitted_reply = omit;
	rejected_reply = reject;
	uke_eva_hfi_put(config, 1024);
	uke_eva_hfi_put(config + 4, 0x04011040);
	assert(uke_eva_vpu5_configure_dme(&link, config, sizeof(config)) == -ENOTCONN);
	assert(!issued && !prepared);
	assert(!uke_eva_vpu5_open_session(&link, cookie) && link.session_cookie == cookie);
	assert(uke_eva_vpu5_open_session(&link, cookie) == -EBUSY);
	assert(issued == 2 && waits == 2);
	assert(uke_eva_vpu5_configure_dme(&link, config, sizeof(config)) == -EINVAL);
	assert(issued == 2 && !prepared);
	uke_eva_hfi_put(config + 8, cookie);
	assert(uke_eva_vpu5_configure_dme(&link, config, sizeof(config)) == result);
	assert(commands[0] == 0x10007 && commands[1] == 0x04011001);
	assert(commands[2] == 0x04011040 && waits == expected_waits);
	assert(prepared == 1 && queues.dme_persist[0].cpu);
	assert(issued == ((failed == 0x04011040 || omit == 0x04011040 ||
			   reject == 0x04011040) ? 3U : 4U));
	if (issued == 4)
		assert(commands[3] == 0x0401104d);
	if (result != -EAGAIN && result)
		assert(uke_eva_vpu5_configure_dme(&link, config, sizeof(config)) == result);
	else
		assert(uke_eva_vpu5_configure_dme(&link, config, sizeof(config)) == -EBUSY);
	assert(prepared == 1);
}

static void check_arp_only(void)
{
	struct uke_eva_dma queues = { .eva = &eva, .firmware_visible = true };
	struct uke_eva_vpu5 link = { .queues = &queues, .irqs_armed = true, .unmasked = true };

	issued = waits = prepared = failed_command = 0;
	assert(!uke_eva_vpu5_test_session(&link, cookie));
	assert(commands[0] == 0x10007 && commands[1] == 0x04011001);
	assert(commands[2] == 0x04011002 && commands[3] == 0x10008);
	assert(issued == 4 && waits == 4 && !link.session_cookie && !prepared);
}

int main(void)
{
	check_arp_only();
	check_dme(0, 0, 0, 0, 4);
	check_dme(0, 0x04011040, 0, -ETIMEDOUT, 3);
	check_dme(0, 0, 0x04011040, -EREMOTEIO, 3);
	check_dme(0, 0x0401104d, 0, -ETIMEDOUT, 4);
	check_dme(0, 0, 0x0401104d, -EREMOTEIO, 4);
	check_dme(0x04011040, 0, 0, -EAGAIN, 2);
	check_dme(0x0401104d, 0, 0, -EAGAIN, 3);
	puts("DME configuration and registration acknowledgements passed");
	return 0;
}
