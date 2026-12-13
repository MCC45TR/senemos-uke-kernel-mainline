/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "uke-fs19xx-bsg.h"

int main(void)
{
	struct uke_rb_bsg_info info = {
		.voltage_enabled = true, .voltage_mode = 1, .voltage_interval_ms = 2000,
	};
	struct uke_rb_envelope response = {
		.header_words = 6, .packet_bytes = 32, .reserved = 0x22,
		.source_domain = 2, .destination_domain = 3, .source_port = 1,
		.destination_port = 0x10000003, .token = UKE_BSG_TOKEN_BASE + 2,
		.opcode = UKE_RB_BASIC_REPLY,
	};
	const unsigned int port = response.destination_port, token = response.token;
	unsigned char payload[UKE_BSG_REQUEST_BYTES], terminal[8] = {};
	const unsigned int expected[] = {0, 0, 0, 32, 0x4040, 0x10001fb5,
					 16, 0, 1, 4210000, 0, 0};
	unsigned int i;

	assert(uke_bsg_wants_voltage(&info));
	info.temperature_enabled = true;
	assert(!uke_bsg_wants_voltage(&info));
	info.temperature_enabled = false;
	info.voltage_interval_ms = 1999;
	assert(!uke_bsg_wants_voltage(&info));
	info.voltage_interval_ms = 2000;
	info.voltage_mode = 2;
	assert(!uke_bsg_wants_voltage(&info));
	info.voltage_mode = 1;
	info.voltage_enabled = false;
	assert(!uke_bsg_wants_voltage(&info));

	assert(uke_bsg_voltage_changed(0, 4210000));
	assert(uke_bsg_voltage_changed(4210000, 4220000));
	assert(uke_bsg_voltage_changed(4210000, 4200000));
	assert(!uke_bsg_voltage_changed(4210000, 4200001));
	assert(!uke_bsg_voltage_changed(4210000, 4219999));
	assert(!uke_bsg_voltage_changed(0, 0));
	assert(!uke_bsg_voltage_changed(0, INT_MIN));
	assert(uke_bsg_voltage_changed(INT_MAX, 1));
	assert(uke_bsg_voltage_changed(1, INT_MAX));

	memset(payload, 0xa5, sizeof(payload));
	uke_bsg_encode(payload, 4210000);
	for (i = 0; i < sizeof(expected) / sizeof(expected[0]); i++)
		assert(uke_rb_word(payload + 4 * i) == expected[i]);

	uke_rb_put(terminal, UKE_BSG_SET_CFG);
	assert(uke_bsg_terminal(&response, port, token, terminal, 8));
	uke_rb_put(terminal + 4, 1);
	assert(uke_bsg_terminal(&response, port, token, terminal, 8));
	assert(!uke_bsg_terminal(&response, port, token, terminal, 4));
	assert(!uke_bsg_terminal(&response, port + 1, token, terminal, 8));
	assert(!uke_bsg_terminal(&response, port, token + 1, terminal, 8));
	assert(!uke_bsg_terminal(&response, port, token, NULL, 8));
	response.opcode = UKE_RB_ACCEPTED;
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));
	response.opcode = UKE_RB_BASIC_REPLY;
	response.reserved = 0x100;
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));
	response.reserved = 0;
	response.packet_bytes = 31;
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));
	response.packet_bytes = 32;
	response.source_port = 0x4040;
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));
	response.source_port = 1;
	response.source_domain = 3;
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));
	response.source_domain = 2;
	uke_rb_put(terminal, UKE_RB_GET_CFG);
	assert(!uke_bsg_terminal(&response, port, token, terminal, 8));

	puts("FourSemi battery demand, voltage delta, FB5 wire and terminal identity verified");
	return 0;
}
