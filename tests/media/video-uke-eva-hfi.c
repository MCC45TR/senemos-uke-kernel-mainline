/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "uke-eva-hfi.h"

typedef uint32_t u32;
typedef uint64_t u64;
#define __packed __attribute__((packed))
#include "cvp-abi.inc"

_Static_assert(sizeof(struct cvp_hfi_queue_table_header) == UKE_EVA_TABLE_HEADER_BYTES,
	       "Cliffs firmware table header size");
_Static_assert(sizeof(struct cvp_hfi_queue_header) == UKE_EVA_QUEUE_HEADER_BYTES,
	       "Cliffs firmware queue header size");
_Static_assert(offsetof(struct cvp_hfi_queue_header, qhdr_rx_req) == UKE_EVA_RX_REQUEST_OFFSET,
	       "Cliffs receive request offset");
_Static_assert(offsetof(struct cvp_hfi_queue_header, qhdr_tx_req) == UKE_EVA_TX_REQUEST_OFFSET,
	       "Cliffs transmit request offset");
_Static_assert(offsetof(struct cvp_hfi_queue_header, qhdr_read_idx) == UKE_EVA_READ_INDEX_OFFSET,
	       "Cliffs consumer index offset");
_Static_assert(offsetof(struct cvp_hfi_queue_header, qhdr_write_idx) == UKE_EVA_WRITE_INDEX_OFFSET,
	       "Cliffs producer index offset");
_Static_assert(HFI_MSG_SYS_INIT_DONE == UKE_EVA_MSG_SYS_INIT_DONE,
	       "Cliffs firmware init completion type");
_Static_assert(offsetof(struct cvp_hfi_msg_sys_init_done_packet,
			 rg_property_data) == 16, "Cliffs firmware init completion prefix");

static void check_table(bool cdsp)
{
	const size_t region = cdsp ? UKE_EVA_CDSP_BYTES : UKE_EVA_HOST_BYTES;
	const uint64_t iova = 0x100000000ULL - region;
	const uintptr_t cookie = 0x10502030109ULL;
	struct cvp_hfi_queue_table_header table = {
		.qtbl_size = UKE_EVA_TABLE_BYTES,
		.qtbl_qhdr0_offset = UKE_EVA_TABLE_HEADER_BYTES,
		.qtbl_qhdr_size = UKE_EVA_QUEUE_HEADER_BYTES,
		.qtbl_num_q = 3,
		.qtbl_num_active_q = 3,
		.device_addr = (void *)cookie,
		.name = "msm_cvp",
	};
	uint8_t *area = malloc(region);

	assert(area);
	memset(area, 0x55, region);
	assert(uke_eva_hfi_init_queues(area, region - 1, iova, cookie, cdsp) == -EINVAL);
	assert(uke_eva_hfi_init_queues(area, region, iova + 1, cookie, cdsp) == -EINVAL);
	assert(uke_eva_hfi_init_queues(area, region, iova + 4096, cookie, cdsp) == -ERANGE);
	assert(area[0] == 0x55);
	assert(uke_eva_hfi_init_queues(area, region, iova, cookie, cdsp) == 0);
	assert(!memcmp(area, &table, sizeof(table)));
	for (unsigned int i = 0; i < UKE_EVA_QUEUE_COUNT; i++) {
		struct cvp_hfi_queue_header header = {
			.qhdr_status = 1,
			.qhdr_start_addr = iova + UKE_EVA_TABLE_BYTES + i * UKE_EVA_QUEUE_BYTES,
			.qhdr_type = 0x01010000 | i,
			.qhdr_q_size = 204800,
			.qhdr_rx_wm = 1,
			.qhdr_tx_wm = 1,
			.qhdr_rx_req = i != 2,
		};

		assert(!memcmp(area + sizeof(table) + i * sizeof(header), &header, sizeof(header)));
	}
	for (size_t offset = UKE_EVA_TABLE_BYTES; offset < region; offset++)
		assert(area[offset] == 0x55);
	free(area);
}

static void check_messages(void)
{
	const uint8_t success[] = { 16, 0, 0, 0, 1, 0, 2, 0,
				    0, 0, 0, 0, 0, 0, 0, 0 };
	const uint32_t invalid_sizes[] = { 0, 4, 10, 32, UINT32_MAX };
	uint8_t ring[32] = { 0 };
	uint8_t packet[sizeof(success)] = { 0 };
	uint32_t next = 0x1234;

	memcpy(ring + 4, success, sizeof(success));
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 1, 5,
					packet, sizeof(packet), &next) == sizeof(success));
	assert(next == 5 && !memcmp(packet, success, sizeof(success)));
	assert(!uke_eva_hfi_sys_init_result(packet, sizeof(packet)));

	memcpy(ring + 28, success, 4);
	memcpy(ring, success + 4, 12);
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, 3,
					packet, sizeof(packet), &next) == sizeof(success));
	assert(next == 3 && !memcmp(packet, success, sizeof(success)));
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, 7,
					packet, sizeof(packet), &next) == -ENODATA);
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 8, 3,
					packet, sizeof(packet), &next) == -EPROTO);
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, UINT32_MAX,
					packet, sizeof(packet), &next) == -EPROTO);
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, 2,
					packet, sizeof(packet), &next) == -EPROTO);
	assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, 3,
					packet, sizeof(packet) - 1, &next) == -EMSGSIZE);
	for (size_t i = 0; i < sizeof(invalid_sizes) / sizeof(invalid_sizes[0]); i++) {
		uke_eva_hfi_put(ring + 28, invalid_sizes[i]);
		assert(uke_eva_hfi_read_message(ring, sizeof(ring), 7, 3,
					       packet, sizeof(packet), &next) == -EPROTO);
	}
	assert(next == 3 && !memcmp(packet, success, sizeof(success)));

	uke_eva_hfi_put(packet + 8, 3);
	assert(uke_eva_hfi_sys_init_result(packet, sizeof(packet)) == -EREMOTEIO);
	uke_eva_hfi_put(packet + 8, 0);
	uke_eva_hfi_put(packet + 12, 1);
	assert(uke_eva_hfi_sys_init_result(packet, sizeof(packet)) == -EPROTO);
	uke_eva_hfi_put(packet + 4, 0x20008);
	assert(uke_eva_hfi_sys_init_result(packet, sizeof(packet)) == -ENOMSG);
	uke_eva_hfi_put(packet, 12);
	uke_eva_hfi_put(packet + 4, HFI_MSG_SYS_INIT_DONE);
	assert(uke_eva_hfi_sys_init_result(packet, 12) == -EPROTO);
	puts("Cliffs EVA HFI: ring wrap, bounds and SYS_INIT reply checks passed.");
}

static void check_init_command(const uint8_t expected[12])
{
	const uint32_t words = UKE_EVA_QUEUE_BYTES / 4;
	uint8_t *area = calloc(1, UKE_EVA_HOST_BYTES);
	uint8_t *header, *ring;
	bool notify = false;

	assert(area);
	assert(!uke_eva_hfi_init_queues(area, UKE_EVA_HOST_BYTES,
					0x4b000000, 1, false));
	header = area + UKE_EVA_TABLE_HEADER_BYTES;
	ring = area + UKE_EVA_TABLE_BYTES;
	assert(uke_eva_hfi_enqueue_sys_init(area + 1, UKE_EVA_HOST_BYTES - 1,
					    &notify) == -EINVAL);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES - 1,
					    &notify) == -EINVAL);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, NULL) == -EINVAL);
	assert(!uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify));
	assert(notify && !memcmp(ring, expected, 12));
	assert(uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == 3);
	assert(!uke_eva_hfi_get(header + UKE_EVA_READ_INDEX_OFFSET));

	/* Three free positions includes the reserved empty/full sentinel. */
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, 6);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify) == -EAGAIN);
	assert(uke_eva_hfi_get(header + UKE_EVA_TX_REQUEST_OFFSET) == 1);
	assert(uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == 3);
	assert(!uke_eva_hfi_get(ring + 12));
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, 7);
	uke_eva_hfi_put(header + UKE_EVA_RX_REQUEST_OFFSET, 0);
	assert(!uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify));
	assert(!notify && !memcmp(ring + 12, expected, 12));
	assert(!uke_eva_hfi_get(header + UKE_EVA_TX_REQUEST_OFFSET));
	assert(uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == 6);

	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, words - 1);
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, words - 1);
	assert(!uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify));
	assert(!memcmp(ring + UKE_EVA_QUEUE_BYTES - 4, expected, 4));
	assert(!memcmp(ring, expected + 4, 8));
	assert(uke_eva_hfi_get(header + UKE_EVA_WRITE_INDEX_OFFSET) == 2);
	assert(!uke_eva_hfi_get(ring + UKE_EVA_QUEUE_BYTES));

	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, words);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify) == -EPROTO);
	uke_eva_hfi_put(header + UKE_EVA_READ_INDEX_OFFSET, 2);
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, UINT32_MAX);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify) == -EPROTO);
	uke_eva_hfi_put(header + UKE_EVA_WRITE_INDEX_OFFSET, 2);
	uke_eva_hfi_put(header + 12, words - 1);
	assert(uke_eva_hfi_enqueue_sys_init(area, UKE_EVA_HOST_BYTES, &notify) == -EPROTO);
	assert(!uke_eva_hfi_get(header + UKE_EVA_TX_REQUEST_OFFSET));
	free(area);
	puts("Cliffs EVA HFI: SYS_INIT publication, doorbell request, wrap and backpressure passed.");
}

int main(void)
{
	const uint8_t sys_init[] = { 12, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0 };
	uint8_t packet[sizeof(sys_init)] = { 0 };

	check_table(false);
	check_table(true);
	uke_eva_hfi_sys_init(packet);
	assert(!memcmp(packet, sys_init, sizeof(packet)));
	puts("Cliffs EVA HFI: host and CDSP layouts, DMA bounds and SYS_INIT bytes passed.");
	check_messages();
	check_init_command(sys_init);
	return 0;
}
