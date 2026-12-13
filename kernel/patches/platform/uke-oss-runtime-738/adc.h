// SPDX-License-Identifier: GPL-2.0-only
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
typedef uint16_t u16;
typedef uint8_t u8;
struct adc5_chip { int dev_data; bool eoc_pending; };
struct adc5_channel_common_prop { int unused; };
#define guard(x) lock
#define lock(x) ((void)0)
#define dev_err(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define BIT(n) (1U << (n))
#define ADC5_USR_DATA_CHECK 0x8000
#define ADC5_GEN3_VADC_SDAM 0
#define ADC5_GEN3_EOC_STS 0x4a
#define ADC5_GEN3_EOC_CHAN_0 BIT(0)
#define ADC5_GEN3_EOC_CLR 0x4b
#define ADC5_GEN3_CH_DATA0(n) (n)
#define get_unaligned_le16(b) ((b)[0] | ((b)[1] << 8))
static unsigned code, fault, reads, clears, configures, polls, status_reads;
static unsigned clear_fails, poll_fails, status_fails;
static u8 status;
static bool sticky;
#define adc5_gen3_poll_wait_hs(a,b) (++polls == poll_fails || fault == 1 ? -EBUSY : 0)
#define adc5_gen3_configure(a,b) (++configures, fault == 2 ? -EACCES : 0)
#define wait_for_completion_timeout(a,b) (fault != 3)
static int adc5_gen3_read(int *p, int sdam, int channel, u8 *result, size_t n)
{
	assert(p && !sdam);
	if (channel == ADC5_GEN3_EOC_STS) {
		assert(n == 1);
		if (++status_reads == status_fails)
			return -ENXIO;
		result[0] = status;
		return 0;
	}
	assert(!channel && n == 2);
	reads++;
	status |= ADC5_GEN3_EOC_CHAN_0;
	if (fault == 4 || fault == 6)
		return -EREMOTEIO;
	result[0] = code;
	result[1] = code >> 8;
	return 0;
}
static int adc5_gen3_status_clear(int *p, int sdam, int reg, u8 *val, size_t n)
{
	assert(p && !sdam && reg == ADC5_GEN3_EOC_CLR && *val == BIT(0) && n == 1);
	assert(status & *val);
	if (++clears == clear_fails || fault == 5 || fault == 6)
		return -EIO;
	if (!sticky)
		status &= ~*val;
	return 0;
}
