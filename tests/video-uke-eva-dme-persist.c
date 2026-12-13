/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>

#include "mock.h"
#include "uke-eva-dma.h"

static struct device eva;
static u8 regions[2];
static dma_addr_t addresses[] = { 0x4b000000, 0x4c000000 };
static const size_t lengths[] = { 4096, 237568 };
static unsigned int allocations, releases;
static bool fail_second;

void *dma_alloc_coherent(struct device *dev, size_t bytes, dma_addr_t *iova, unsigned int flags)
{
	unsigned int index = allocations++;

	assert(index < 2 && dev == &eva && bytes == lengths[index] && flags == GFP_KERNEL);
	*iova = addresses[index];
	return index == 1 && fail_second ? NULL : &regions[index];
}

void dma_free_coherent(struct device *dev, size_t bytes, void *data, dma_addr_t iova)
{
	size_t index = (u8 *)data - regions;

	assert(index < 2 && dev == &eva && bytes == lengths[index] && iova == addresses[index]);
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

static void init_config(u8 *config, u32 width, u32 height, bool disable_gce, bool ftext)
{
	memset(config, 0, 1024);
	uke_eva_hfi_put(config, 1024);
	uke_eva_hfi_put(config + 4, 0x04011040);
	uke_eva_hfi_put(config + 0x2c, 3840);
	uke_eva_hfi_put(config + 0x30, 2160);
	uke_eva_hfi_put(config + 0x34, 2);
	uke_eva_hfi_put(config + 0x78, width);
	uke_eva_hfi_put(config + 0x7c, height);
	uke_eva_hfi_put(config + 0xcc, ftext);
	uke_eva_hfi_put(config + 0xf0, disable_gce ? 3 : 0);
}

static void check_sizes(void)
{
	const struct {
		u32 width, height, second;
	} cases[] = {
		{ 0, 0, 172544 },
		{ 256, 128, 180736 },
		{ 264, 128, 189952 },
		{ 512, 256, 205312 },
		{ 512, 264, 207360 },
		{ 1024, 256, 217600 },
		{ 1024, 512, 217600 },
		{ 1024, 536, 207360 },
		{ 1920, 1080, 237568 },
		{ 3840, 2160, 275968 },
		{ 1920, 1920, 287744 },
		{ 7440, 7440, 295424 },
	};
	u8 config[1024];
	struct uke_eva_dme_persist_sizes sizes;
	unsigned int i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		init_config(config, cases[i].width, cases[i].height, false, false);
		assert(!uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes));
		assert(sizes.first == 4096 && sizes.second == cases[i].second);
		init_config(config, cases[i].width, cases[i].height, true, true);
		assert(!uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes));
		assert(sizes.first == 11112448 && sizes.second == cases[i].second + 256);
	}

	sizes = (struct uke_eva_dme_persist_sizes) { 42, 43 };
	init_config(config, 7441, 7440, false, false);
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes) == -ERANGE);
	init_config(config, UINT32_MAX, 1080, false, false);
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes) == -ERANGE);
	init_config(config, 0x40000000, 7, false, false);
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes) == -ERANGE);
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config) - 1, &sizes) == -EMSGSIZE);
	config[0] ^= 1;
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes) == -EPROTO);
	config[0] ^= 1;
	config[0x34] = 3;
	assert(uke_eva_hfi_dme_persist_sizes(config, sizeof(config), &sizes) == -EOPNOTSUPP);
	assert(sizes.first == 42 && sizes.second == 43);
}

static void check_dma_and_packets(void)
{
	static const u8 expected[176] = {
		0xb0, 0, 0, 0, 0x4d, 0x10, 1, 4, 0x58, 0, 0, 0, 0x32,
		[44] = 0, 0, 0, 0x4b, 0, 0x10, 0, 0,
		[88] = 0, 0, 0, 0x4c, 0, 0xa0, 3, 0,
	};
	u8 reply[48] = { 48, 0, 0, 0, 0x34, 0x10, 2, 4, 0x58, [16] = 0x32 };
	struct uke_eva_dma queues = { .eva = &eva };
	struct uke_eva_dme_buffer buffers[2] = { };
	u8 config[1024], packet[176];

	init_config(config, 1920, 1080, false, false);
	assert(uke_eva_dma_prepare_dme_persist(&queues, config, sizeof(config),
					      buffers) == -EHOSTDOWN);
	assert(!allocations && !releases && !buffers[0].iova && !buffers[1].iova);
	queues.firmware_visible = true;
	fail_second = true;
	assert(uke_eva_dma_prepare_dme_persist(&queues, config, sizeof(config),
					      buffers) == -ENOMEM);
	assert(allocations == 2 && releases == 1 && !queues.dme_persist[0].cpu);
	assert(!queues.dme_persist[1].cpu && !buffers[0].iova && !buffers[1].iova);

	allocations = 0;
	fail_second = false;
	addresses[1]++;
	assert(uke_eva_dma_prepare_dme_persist(&queues, config, sizeof(config),
					      buffers) == -ERANGE);
	assert(allocations == 2 && releases == 3 && !queues.dme_persist[0].cpu);
	assert(!queues.dme_persist[1].cpu && !buffers[0].iova && !buffers[1].iova);
	addresses[1]--;
	allocations = 0;
	assert(!uke_eva_dma_prepare_dme_persist(&queues, config, sizeof(config), buffers));
	assert(uke_eva_dma_prepare_dme_persist(&queues, config, sizeof(config),
					      buffers) == -EBUSY);
	assert(allocations == 2 && releases == 3);
	assert(uke_eva_hfi_dme_persist_packet(packet, sizeof(packet), 0x58, 0x32,
					     buffers) == sizeof(expected));
	assert(!memcmp(packet, expected, sizeof(packet)));
	buffers[1].iova = buffers[0].iova;
	assert(uke_eva_hfi_dme_persist_packet(packet, sizeof(packet), 0x58, 0x32,
					     buffers) == -EINVAL);
	buffers[1].iova = 0xdafff000;
	assert(uke_eva_hfi_dme_persist_packet(packet, sizeof(packet), 0x58, 0x32,
					     buffers) == -ERANGE);
	assert(!memcmp(packet, expected, sizeof(packet)));
	assert(!uke_eva_hfi_dme_control_result(reply, sizeof(reply), 0x04021034, 0x58, 0x32));
	assert(uke_eva_hfi_dme_control_result(reply, sizeof(reply), 0x04021034,
					     0x56, 0x32) == -ESTALE);
	assert(uke_eva_hfi_dme_control_result(reply, sizeof(reply), 0x04021034,
					     0x58, 0x33) == -ESTALE);
	reply[12] = 1;
	assert(uke_eva_hfi_dme_control_result(reply, sizeof(reply), 0x04021034,
					     0x58, 0x32) == -EREMOTEIO);
	assert(uke_eva_dma_release(&queues, false) == -EBUSY && releases == 3);
	assert(!uke_eva_dma_release(&queues, true) && releases == 5 && !queues.eva);
	assert(!uke_eva_dma_release(&queues, true) && releases == 5);
}

int main(void)
{
	check_sizes();
	check_dma_and_packets();
	puts("DME persistent sizes, registration, unwind, and retirement passed");
	return 0;
}
