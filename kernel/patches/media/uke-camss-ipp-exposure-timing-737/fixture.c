/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;

struct csid_device {
	void *base;
	u32 id;
};

static bool enabled;
static u32 registers[0x404 / 4];
static u32 altered_register;
static unsigned int reads[0x404 / 4], events;
static bool eof_ok, sof_ok;

static u32 readl(const void *address)
{
	unsigned int index = (const u32 *)address - registers;

	assert(index < sizeof(registers) / sizeof(registers[0]));
	return registers[index] + (++reads[index] == 2 && index * 4 == altered_register);
}

static bool trace_camss_7675_ipp_done_enabled(void)
{
	return enabled;
}

static void trace_camss_7675_ipp_done(u32 csid, u32 groups, u32 raw_id, u64 eof,
				    u64 previous, bool stable_eof, u64 sof,
				    u64 previous_sof, bool stable_sof)
{
	assert(csid == 1 && groups == 0x11 && raw_id == 120);
	assert(eof == ((1ULL << 32) + 1880) && previous == ((1ULL << 32) + 1280));
	assert(sof == ((1ULL << 32) + 1900) && previous_sof == ((1ULL << 32) + 1300));
	events++;
	eof_ok = stable_eof;
	sof_ok = stable_sof;
}

#include "fixture-driver.inc"

static void set_pair(unsigned int offset, u32 low)
{
	registers[offset / 4] = low;
	registers[offset / 4 + 1] = 1;
}

int main(void)
{
	static const u32 changed[] = {0, 0x3a8, 0x398, 0x3a0};
	struct csid_device camera = {registers, 1};
	size_t i;

	set_pair(CSID_860_IPP_EOF_CURRENT, 1880);
	set_pair(CSID_860_IPP_EOF_PREVIOUS, 1280);
	set_pair(CSID_860_IPP_SOF_CURRENT, 1900);
	set_pair(CSID_860_IPP_SOF_PREVIOUS, 1300);
	registers[CSID_860_IPP_FRAME_ID / 4] = 120;
	csid_7675_trace_ipp_done(&camera, 0x11);
	enabled = true;
	csid_7675_trace_ipp_done(&camera, 0);
	assert(!events);
	for (i = 0; i < sizeof(reads) / sizeof(reads[0]); i++)
		assert(!reads[i]);

	for (i = 0; i < sizeof(changed) / sizeof(changed[0]); i++) {
		memset(reads, 0, sizeof(reads));
		altered_register = changed[i];
		csid_7675_trace_ipp_done(&camera, 0x11);
		assert(eof_ok == (altered_register != 0x3a8));
		assert(sof_ok == (altered_register != 0x398 && altered_register != 0x3a0));
	}
	assert(events == 4);
	puts("Unarmed IRQ performs no MMIO. Trace distinguishes EOF and SOF latch changes.");
}
