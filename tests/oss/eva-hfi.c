// SPDX-License-Identifier: GPL-2.0-only
/* Synthetic replies only. Never open a device or invoke firmware. */
#include <assert.h>
#include <stdio.h>
#include "uke-eva-hfi.h"

static void check_session(void)
{
	uint8_t msg[28] = { 0 };

	/* A 28-byte event is not an acknowledgement of SESSION_INIT. */
	uke_eva_hfi_put(msg, 28);
	uke_eva_hfi_put(msg + 4, 0x00021001);
	assert(uke_eva_hfi_session_result(msg, 28, UKE_EVA_SESSION_OPEN, 3) == -ENOMSG);

	uke_eva_hfi_put(msg, 24);
	uke_eva_hfi_put(msg + 4, 0x00020006);
	uke_eva_hfi_put(msg + 8, 3);
	assert(!uke_eva_hfi_session_result(msg, 24, UKE_EVA_SESSION_OPEN, 3));
	assert(uke_eva_hfi_session_result(msg, 24, UKE_EVA_SESSION_OPEN, 4) == -ESTALE);
	uke_eva_hfi_put(msg + 12, 1);
	assert(uke_eva_hfi_session_result(msg, 24, UKE_EVA_SESSION_OPEN, 3) == -EREMOTEIO);
	uke_eva_hfi_put(msg + 16, 2);
	assert(uke_eva_hfi_session_result(msg, 24, UKE_EVA_SESSION_OPEN, 3) == -EPROTO);
}

static void check_frames(void)
{
	const uint64_t txn = (UINT64_C(1) << 32) | 7;
	uint8_t ring[128], frame[48] = { 0 }, out[48];
	const uint32_t words = sizeof(ring) / 4;
	uint32_t start, end, next;
	size_t i;

	uke_eva_hfi_put(frame, sizeof(frame));
	uke_eva_hfi_put(frame + 4, 0x04021050);
	uke_eva_hfi_put(frame + 8, 3);
	uke_eva_hfi_put(frame + 28, (uint32_t)txn);
	uke_eva_hfi_put(frame + 32, txn >> 32);
	for (start = 0; start < words; ++start) {
		memset(ring, 0, sizeof(ring));
		for (i = 0; i < sizeof(frame); ++i)
			ring[(start * 4 + i) % sizeof(ring)] = frame[i];
		end = (start + sizeof(frame) / 4) % words;
		next = UINT32_MAX;
		assert(uke_eva_hfi_read_message(ring, sizeof(ring), start,
			(end + words - 1) % words, out, sizeof(out), &next) == -EPROTO);
		assert(next == UINT32_MAX);
		assert(uke_eva_hfi_read_message(ring, sizeof(ring), start,
			end, out, sizeof(out) - 1, &next) == -EMSGSIZE);
		assert(next == UINT32_MAX);
		assert(uke_eva_hfi_read_message(ring, sizeof(ring), start,
			end, out, sizeof(out), &next) == sizeof(out));
		assert(next == end && !memcmp(out, frame, sizeof(out)));
		assert(!uke_eva_hfi_dme_frame_result(out, sizeof(out), 3, txn));
		assert(uke_eva_hfi_dme_frame_result(out, sizeof(out), 4, txn) == -ESTALE);
		assert(uke_eva_hfi_dme_frame_result(out, sizeof(out), 3, 7) == -ESTALE);
		assert(uke_eva_hfi_dme_frame_result(out, sizeof(out), 3, txn + 1) == -ESTALE);
		uke_eva_hfi_put(out + 12, 1);
		assert(uke_eva_hfi_dme_frame_result(out, sizeof(out), 3, txn) == -EREMOTEIO);
	}
}

int main(void)
{
	check_session();
	check_frames();
	puts("PASS EVA session responses and DME frame delivery at all 32 ring positions");
	return 0;
}
