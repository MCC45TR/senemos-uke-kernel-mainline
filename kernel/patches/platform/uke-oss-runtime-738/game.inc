// SPDX-License-Identifier: GPL-2.0-or-later
static unsigned int command, enabled, fault, stage, reads, writes, guards;
static int check(void *ctx)
{
	return ++guards == fault && fault <= 6 ? -ESHUTDOWN : 0;
}
static void delay(void *ctx, unsigned int ms)
{
	assert(ms == 20 || ms == 35);
}
static int write_command(void *ctx, u32 addr, const void *data, size_t len, bool fast)
{
	const u8 *p = data;
	assert(addr == 0x11c450 && !fast && p[0] == 0xbf && p[1] == command);
	if (!writes)
		assert(len == 5 && !p[2] && p[3] == enabled && !p[4]);
	else
		assert(len == 3 && p[2] == 1 && writes == 1);
	writes++;
	return ++stage + 10 == fault && fault <= 14 ? -EREMOTEIO : 0;
}
static int read_reply(void *ctx, u32 addr, void *data, size_t len, bool fast)
{
	u8 *p = data;

	assert(addr == 0x11c450 && !fast && len == (writes == 1 ? 1 : 5));
	reads++;
	memset(data, 0, len);
	if (len == 5)
		p[3] = enabled ^ (fault == 16);
	p[0] = fault == (writes == 1 ? 15 : 17);
	return ++stage + 10 == fault && fault <= 14 ? -EREMOTEIO : 0;
}
#include "charger-state.inc"
int main(void)
{
	const struct nvt_uke_io io = { .read = read_reply, .write = write_command,
		.check_ready = check, .delay_ms = delay };
	for (command = 15; command <= 16; command++)
	for (enabled = 0; enabled < 2; enabled++)
	for (fault = 0; fault <= 17; fault++) {
		if (fault > 6 && fault <= 10)
			continue;
		stage = reads = writes = guards = 0;
		int rc = command == 15 ? nvt_uke_game_mode(&io, enabled) :
					 nvt_uke_charger(&io, enabled);
		if (!fault)
			assert(!rc && reads == 2 && writes == 2 && guards == 6);
		else if (fault <= 6)
			assert(rc == -ESHUTDOWN && guards == fault);
		else if (fault <= 14)
			assert(rc == -EREMOTEIO && stage == fault - 10);
		else if (fault == 16)
			assert(rc == -EPROTO);
		else
			assert(rc == -ETIMEDOUT && reads == (fault == 15 ? 25 : 26));
	}
	charger_state(&io);
	puts("NT36532: game mode and charger, 56 protocol cases passed");
}
