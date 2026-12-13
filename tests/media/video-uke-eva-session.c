/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "uke-eva-hfi.h"

typedef uint32_t u32;
typedef uint64_t u64;
#define __packed __attribute__((packed))
#include "cvp-abi.inc"

static void check_session_packets(void)
{
	const u32 cookie = 0x1248ace0;
	const struct cvp_hfi_cmd_sys_session_init_packet open = {
		.size = sizeof(open),
		.packet_type = HFI_CMD_SYS_SESSION_INIT,
		.session_id = cookie,
		.session_type = 2,
		.session_kmask = UINT32_MAX,
	};
	const struct {
		u32 command;
		u32 reply;
		size_t reply_bytes;
	} operations[] = {
		{ HFI_CMD_SYS_SESSION_INIT, HFI_MSG_SYS_SESSION_INIT_DONE,
		  sizeof(struct cvp_hfi_msg_sys_session_init_done_packet) },
		{ HFI_CMD_SESSION_EVA_START, HFI_MSG_SESSION_EVA_START,
		  sizeof(struct cvp_hfi_msg_sys_session_ctrl_done_packet) },
		{ HFI_CMD_SESSION_EVA_STOP, HFI_MSG_SESSION_EVA_STOP,
		  sizeof(struct cvp_hfi_msg_sys_session_ctrl_done_packet) },
		{ HFI_CMD_SYS_SESSION_END, HFI_MSG_SYS_SESSION_END_DONE,
		  sizeof(struct cvp_hfi_msg_sys_session_end_done_packet) },
	};
	uint8_t command[sizeof(open)];
	uint8_t reply[sizeof(struct cvp_hfi_msg_sys_session_ctrl_done_packet)];

	assert(uke_eva_hfi_session_command(command, sizeof(command), -1, cookie) == -EINVAL);
	assert(uke_eva_hfi_session_command(command, sizeof(command), UKE_EVA_SESSION_OPEN, 0) == -EINVAL);
	assert(uke_eva_hfi_session_command(command, sizeof(command) - 1, UKE_EVA_SESSION_OPEN,
					   cookie) == -EMSGSIZE);
	for (unsigned int step = UKE_EVA_SESSION_OPEN; step <= UKE_EVA_SESSION_END; step++) {
		const struct cvp_hal_session_cmd_pkt control = {
			.size = sizeof(control), .packet_type = operations[step].command,
			.session_id = cookie,
		};
		const bool opening = step == UKE_EVA_SESSION_OPEN;
		const size_t bytes = operations[step].reply_bytes;
		const size_t request_bytes = opening ? sizeof(open) : sizeof(control);

		memset(command, 0x5a, sizeof(command));
		assert(uke_eva_hfi_session_command(command, sizeof(command), step, cookie) ==
		       (int)request_bytes);
		if (opening) {
			assert(!memcmp(command, &open, sizeof(open)));
		} else {
			assert(!memcmp(command, &control, sizeof(control)));
			assert(command[sizeof(control)] == 0x5a);
		}

		memset(reply, 0, sizeof(reply));
		uke_eva_hfi_put(reply, bytes);
		uke_eva_hfi_put(reply + 4, operations[step].reply);
		uke_eva_hfi_put(reply + 8, cookie);
		assert(uke_eva_hfi_session_result(reply, bytes, step, cookie) == 0);
		assert(uke_eva_hfi_session_result(reply, bytes, step, cookie + 1) == -ESTALE);
		assert(uke_eva_hfi_session_result(reply, bytes, (step + 1) % 4, cookie) == -ENOMSG);
		uke_eva_hfi_put(reply + 12, 3);
		assert(uke_eva_hfi_session_result(reply, bytes, step, cookie) == -EREMOTEIO);
		uke_eva_hfi_put(reply + 12, 0);
		uke_eva_hfi_put(reply, bytes - 4);
		assert(uke_eva_hfi_session_result(reply, bytes - 4, step, cookie) == -EPROTO);
		if (opening) {
			uke_eva_hfi_put(reply, bytes);
			uke_eva_hfi_put(reply + 16, 2);
			assert(uke_eva_hfi_session_result(reply, bytes, step, cookie) == -EPROTO);
		}
	}
	uke_eva_hfi_put(reply, 20);
	assert(uke_eva_hfi_session_result(reply, 20, UKE_EVA_SESSION_END, cookie) == -EPROTO);
}

static void check_frame_sized_publication(void)
{
	const u32 words = UKE_EVA_QUEUE_BYTES / 4;
	uint8_t *area = calloc(1, UKE_EVA_HOST_BYTES);
	uint8_t packet[580], *header, *ring;
	bool notify = false;

	assert(area);
	assert(!uke_eva_hfi_init_queues(area, UKE_EVA_HOST_BYTES, 0x4b000000, 1, false));
	header = area + UKE_EVA_TABLE_HEADER_BYTES;
	ring = area + UKE_EVA_TABLE_BYTES;
	memset(packet, 0x55, sizeof(packet));
	uke_eva_hfi_put(packet, sizeof(packet));
	uke_eva_hfi_put(packet + 4, HFI_CMD_SESSION_EVA_DME_ONLY_FRAME);
	assert(uke_eva_hfi_enqueue(area, UKE_EVA_HOST_BYTES, packet, sizeof(packet) - 4,
				   &notify) == -EINVAL);
	assert(!uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET));
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, words - 1);
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, 144);
	assert(uke_eva_hfi_enqueue(area, UKE_EVA_HOST_BYTES, packet, sizeof(packet),
				   &notify) == -EAGAIN);
	assert(uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == words - 1);
	assert(!uke_eva_hfi_get(ring + UKE_EVA_QUEUE_BYTES - 4));
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, 145);
	assert(!uke_eva_hfi_enqueue(area, UKE_EVA_HOST_BYTES, packet, sizeof(packet), &notify));
	assert(notify && uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == 144);
	assert(!memcmp(ring + UKE_EVA_QUEUE_BYTES - 4, packet, 4));
	assert(!memcmp(ring, packet + 4, sizeof(packet) - 4));
	assert(ring[sizeof(packet) - 4] == 0);
	free(area);
}

int main(void)
{
	check_session_packets();
	check_frame_sized_publication();
	puts("Fitted EVA session command bytes, reply correlation and DME-sized ring publication passed.");
	return 0;
}
