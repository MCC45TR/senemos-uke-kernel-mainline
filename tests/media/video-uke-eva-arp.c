/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include "mock.h"
#include "uke-eva-dma.h"
#include "uke-eva-hfi.h"
#include "dme-reply-types.inc"

#define __packed __attribute__((packed))
#include "cvp-abi.inc"

static struct device eva;
static u8 arp;
static dma_addr_t next_iova;
static bool refuse_allocation;
static unsigned int allocations, releases;

void *dma_alloc_coherent(struct device *dev, size_t bytes, dma_addr_t *iova, unsigned int flags)
{
	assert(dev == &eva && bytes == ARP_BUF_SIZE && flags == GFP_KERNEL);
	allocations++;
	*iova = next_iova;
	return refuse_allocation ? NULL : &arp;
}

void dma_free_coherent(struct device *dev, size_t bytes, void *data, dma_addr_t iova)
{
	assert(dev == &eva && bytes == ARP_BUF_SIZE && data == &arp && iova == next_iova);
	releases++;
}

void dma_unmap_sgtable(struct device *dev, struct sg_table *table, int direction, unsigned long attrs)
{
	assert(!dev && !table && !direction && !attrs);
}

void sg_free_table(struct sg_table *table)
{
	assert(!table);
}

void of_reserved_mem_device_release(struct device *dev)
{
	assert(!dev);
}

#include "arp-dma-production.inc"

static void check_buffer(void)
{
	struct uke_eva_dma queues = { .eva = &eva };

	assert(uke_eva_dma_prepare_arp(&queues) == -EHOSTDOWN && !allocations);
	queues.firmware_visible = true;
	refuse_allocation = true;
	assert(uke_eva_dma_prepare_arp(&queues) == -ENOMEM && !queues.arp && !releases);
	refuse_allocation = false;
	next_iova = 0x4b000001;
	assert(uke_eva_dma_prepare_arp(&queues) == -ERANGE && !queues.arp && releases == 1);
	next_iova = 0xdad01000;
	assert(uke_eva_dma_prepare_arp(&queues) == -ERANGE && !queues.arp && releases == 2);
	next_iova = 0xdad00000;
	assert(!uke_eva_dma_prepare_arp(&queues) && queues.arp == &arp);
	assert(queues.arp_iova == next_iova && allocations == 4);
	assert(uke_eva_dma_prepare_arp(&queues) == -EBUSY && allocations == 4);
	assert(uke_eva_dma_release(&queues, false) == -EBUSY && releases == 2 && queues.arp);
	assert(!uke_eva_dma_release(&queues, true) && releases == 3 && !queues.arp && !queues.eva);
	assert(!uke_eva_dma_release(&queues, true) && releases == 3);
}

static void check_packets(void)
{
	const u32 cookie = 0x1050a080;
	const struct cvp_hfi_cmd_session_set_buffers_packet setup = {
		.size = sizeof(setup), .packet_type = HFI_CMD_SESSION_CVP_SET_BUFFERS,
		.session_id = cookie, .buf_type = { .iova = 0x4b000000, .size = ARP_BUF_SIZE },
	};
	const struct cvp_session_release_buffers_packet release = {
		.size = sizeof(release), .packet_type = HFI_CMD_SESSION_CVP_RELEASE_BUFFERS,
		.session_id = cookie, .num_buffers = 1,
	};
	struct cvp_hfi_msg_session_hdr reply = {
		.size = sizeof(reply), .packet_type = HFI_MSG_SESSION_CVP_SET_BUFFERS,
		.session_id = cookie,
	};
	u8 packet[sizeof(setup)];

	assert(uke_eva_hfi_session_packet(packet, sizeof(packet), UKE_EVA_SESSION_SET_ARP,
					  cookie, 0) == -EINVAL);
	assert(uke_eva_hfi_session_packet(packet, sizeof(packet), UKE_EVA_SESSION_SET_ARP,
					  cookie, 0x100000000ULL) == -ERANGE);
	assert(uke_eva_hfi_session_packet(packet, sizeof(packet) - 1, UKE_EVA_SESSION_SET_ARP,
					  cookie, setup.buf_type.iova) == -EMSGSIZE);
	assert(uke_eva_hfi_session_packet(packet, sizeof(packet), UKE_EVA_SESSION_SET_ARP,
					  cookie, setup.buf_type.iova) == sizeof(setup));
	assert(!memcmp(packet, &setup, sizeof(setup)));
	assert(uke_eva_hfi_session_command(packet, sizeof(packet), UKE_EVA_SESSION_RELEASE_ARP,
					   cookie) == sizeof(release));
	assert(!memcmp(packet, &release, sizeof(release)));
	assert(!uke_eva_hfi_session_result((const u8 *)&reply, sizeof(reply),
					   UKE_EVA_SESSION_SET_ARP, cookie));
	assert(uke_eva_hfi_session_result((const u8 *)&reply, sizeof(reply),
					  UKE_EVA_SESSION_RELEASE_ARP, cookie) == -ENOMSG);
	reply.packet_type = HFI_MSG_SESSION_CVP_RELEASE_BUFFERS;
	reply.error_type = 3;
	assert(uke_eva_hfi_session_result((const u8 *)&reply, sizeof(reply),
					  UKE_EVA_SESSION_RELEASE_ARP, cookie) == -EREMOTEIO);
}

struct uke_eva_vpu5 {
	struct { unsigned int count; } reply;
	int result;
	bool reply_lock;
	struct uke_eva_vpu5_expected_reply expected;
	u8 message[48];
};

#define spin_lock_irqsave(lock, flags) do { assert(!*(lock)); *(lock) = true; (flags) = 1; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { assert(*(lock) && (flags) == 1); *(lock) = false; } while (0)
#define atomic_read(value) (*(value))
#define atomic_set(value, next) (*(value) = (next))
#define complete(reply) ((reply)->count++)

static int atomic_cmpxchg(int *value, int expected, int next)
{
	int old = *value;

	if (old == expected)
		*value = next;
	return old;
}

static struct cvp_hfi_msg_session_hdr events[3];
static unsigned int event_count, consumed;

static int eva_vpu5_receive(struct uke_eva_vpu5 *link)
{
	if (consumed == event_count)
		return -ENODATA;
	memcpy(link->message, &events[consumed++], sizeof(events[0]));
	return sizeof(events[0]);
}

#include "arp-reply-production.inc"

static void check_replies(void)
{
	struct uke_eva_vpu5 link = {
		.result = EVA_HFI_REPLY_PENDING,
		.expected = {
			.kind = UKE_EVA_VPU5_SESSION,
			.session = 31,
			.step = UKE_EVA_SESSION_SET_ARP,
		},
	};

	events[0].size = sizeof(events[0]);
	events[0].packet_type = HFI_MSG_SESSION_CVP_SET_BUFFERS;
	events[0].session_id = 30;
	events[1] = events[0];
	events[1].session_id = link.expected.session;
	events[2] = events[1];
	events[2].packet_type = HFI_MSG_SESSION_CVP_RELEASE_BUFFERS;
	event_count = 3;
	eva_vpu5_drain_reply(&link);
	assert(consumed == event_count && !link.result && link.reply.count == 1);
	eva_vpu5_fault(&link, -EIO);
	assert(link.result == -EIO && link.reply.count == 1);

	link.result = EVA_HFI_REPLY_PENDING;
	consumed = 0;
	event_count = 1;
	eva_vpu5_drain_reply(&link);
	assert(link.result == EVA_HFI_REPLY_PENDING && link.reply.count == 1);
	eva_vpu5_fault(&link, -ETIMEDOUT);
	assert(link.result == -ETIMEDOUT && link.reply.count == 2);
}

int main(void)
{
	check_buffer();
	check_packets();
	check_replies();
	puts("Fitted EVA ARP bytes, retained DMA, reply drain and sticky fault cases passed.");
	return 0;
}
