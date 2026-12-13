/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>

#include "uke-eva-hfi.h"

static const struct uke_eva_dme_frame frame = {
	.session = 0xaabbccdd,
	.stream = 3,
	.transaction = 0x123456789abcdef0ULL,
	.client_tag = 0x7654321012345678ULL,
	.buffers = {
		[0] = { 0x4b000000, 12533760 },
		[9] = { 0x50000000, 244 },
		[10] = { 0x51000000, 1024 },
		[11] = { 0xdaffffff, 1 },
	},
};

static const uke_eva_u8 command[580] = {
	0x44, 0x02, 0, 0, 0x41, 0x10, 1, 4,
	0xdd, 0xcc, 0xbb, 0xaa, 0xf0, 0xde, 0xbc, 0x9a,
	0x78, 0x56, 0x34, 0x12, 0x10, 0x32, 0x54, 0x76,
	0xf0, 0xde, 0xbc, 0x9a, 0x78, 0x56, 0x34, 0x12,
	[40] = 3, [44] = 1,
	[52] = 0, 0, 0, 0x4b, 0, 0x40, 0xbf, 0,
	[448] = 0, 0, 0, 0x50, 0xf4, 0, 0, 0,
	[492] = 0, 0, 0, 0x51, 0, 4, 0, 0,
	[536] = 0xff, 0xff, 0xff, 0xda, 1, 0, 0, 0,
};

static const uke_eva_u8 reply[48] = {
	48, 0, 0, 0, 0x50, 0x10, 2, 4,
	0xdd, 0xcc, 0xbb, 0xaa,
	[28] = 0xf0, 0xde, 0xbc, 0x9a, 0x78, 0x56, 0x34, 0x12,
	[44] = 3,
};

static void check_command(void)
{
	uke_eva_u8 packet[sizeof(command) + 4];

	memset(packet, 0xa5, sizeof(packet));
	assert(uke_eva_hfi_dme_frame_packet(packet, sizeof(command), &frame) ==
	       sizeof(command));
	assert(!memcmp(packet, command, sizeof(command)));
	assert(!memcmp(packet + sizeof(command), "\xa5\xa5\xa5\xa5", 4));
	assert(uke_eva_hfi_iova_in_window(0x4b000000, 1));
	assert(uke_eva_hfi_iova_in_window(0xdaffffff, 1));
	assert(!uke_eva_hfi_iova_in_window(0x4b000000, 0));
	assert(!uke_eva_hfi_iova_in_window(0xdaffffff, 2));
	assert(!uke_eva_hfi_iova_in_window(0x4b000000, SIZE_MAX));
}

static void reject_command(const struct uke_eva_dme_frame *input, size_t capacity,
			    int error)
{
	uke_eva_u8 packet[sizeof(command)], before[sizeof(packet)];

	memset(packet, 0xa5, sizeof(packet));
	memcpy(before, packet, sizeof(packet));
	assert(uke_eva_hfi_dme_frame_packet(packet, capacity, input) == error);
	assert(!memcmp(packet, before, sizeof(packet)));
}

static void check_bad_commands(void)
{
	struct uke_eva_dme_frame invalid = frame;

	reject_command(NULL, sizeof(command), -EINVAL);
	reject_command(&frame, sizeof(command) - 1, -EMSGSIZE);
	invalid.session = 0;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.stream = UINT32_MAX;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.transaction = 0;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid.transaction = 0x8000000000000001ULL;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.buffers[0].bytes = 0;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.buffers[9].bytes = 243;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.buffers[10].bytes = 1023;
	reject_command(&invalid, sizeof(command), -EINVAL);
	invalid = frame;
	invalid.buffers[10].iova++;
	reject_command(&invalid, sizeof(command), -ERANGE);
	invalid = frame;
	invalid.buffers[11].bytes++;
	reject_command(&invalid, sizeof(command), -ERANGE);
	invalid = frame;
	invalid.buffers[0].iova--;
	reject_command(&invalid, sizeof(command), -ERANGE);
	invalid = frame;
	invalid.buffers[1].iova = 0x50000000;
	reject_command(&invalid, sizeof(command), -ERANGE);
	invalid = frame;
	invalid.buffers[1].bytes = 1;
	reject_command(&invalid, sizeof(command), -ERANGE);
}

static void check_reply(void)
{
	uke_eva_u8 message[sizeof(reply)];
	uke_eva_u32 session = frame.session;
	uke_eva_u64 transaction = frame.transaction;

	assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), session, transaction) == 0);
	assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), session + 1,
					   transaction) == -ESTALE);
	assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), session,
					   transaction + (1ULL << 32)) == -ESTALE);
	assert(uke_eva_hfi_dme_frame_result(reply, sizeof(reply), session, 0) == -EINVAL);
	assert(uke_eva_hfi_dme_frame_result(reply, 7, session, transaction) == -EPROTO);

	memcpy(message, reply, sizeof(message));
	message[0] = 44;
	assert(uke_eva_hfi_dme_frame_result(message, 44, session, transaction) == -EPROTO);
	assert(uke_eva_hfi_dme_frame_result(message, 48, session, transaction) == -EPROTO);
	message[0] = 48;
	message[4] = 0x58;
	assert(uke_eva_hfi_dme_frame_result(message, 48, session, transaction) == -ENOMSG);
	message[4] = 0x50;
	message[12] = 1;
	assert(uke_eva_hfi_dme_frame_result(message, 48, session, transaction) == -EREMOTEIO);
	message[12] = 0;
	message[35] |= 0x80;
	assert(uke_eva_hfi_dme_frame_result(message, 48, session, transaction) == -ESTALE);
}

int main(void)
{
	check_command();
	check_bad_commands();
	check_reply();
	puts("DME frame bytes, DMA bounds, and 64-bit reply correlation passed");
	return 0;
}
