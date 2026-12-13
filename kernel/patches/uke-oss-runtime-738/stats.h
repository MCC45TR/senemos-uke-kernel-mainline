// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef unsigned long long u64;
struct seq_file { void *private; char buf[512]; };
struct subsystem_data { int pid, smem_item; };
struct sleep_stats { u32 stat_type, count; u64 last_entered_at, last_exited_at, accumulated; };
static struct sleep_stats shared;
static size_t length;
static u64 counter;
static int busy, barriers;
#define IS_ERR(p) (!(p))
#define READ_ONCE(x) (x)
#define check_add_overflow(a,b,p) __builtin_add_overflow(a,b,p)
#define arch_timer_read_counter() counter
#define seq_printf(s, ...) snprintf((s)->buf + strlen((s)->buf), sizeof((s)->buf) - strlen((s)->buf), __VA_ARGS__)
static struct sleep_stats *qcom_smem_get(int pid, int item, size_t *size)
{
	*size = length;
	return length ? &shared : NULL;
}
#define __iomem
struct stats_data { bool appended_stats_avail; void *base; };
struct appended_stats { u32 client_votes, reserved[3]; };
static struct {
	struct sleep_stats stat;
	struct appended_stats appended;
} mmio;
static int reads, vote_reads, field;
static bool with_votes;

static void memcpy_fromio(void *dest, const void *src, size_t n)
{
	if (src == &mmio.stat) {
		assert(n == sizeof(mmio.stat));
		reads++;
	} else {
		assert(with_votes && src == &mmio.appended);
		assert(n == sizeof(u32));
		vote_reads++;
	}
	memcpy(dest, src, n);
}

static void rmb(void)
{
	if (++barriers > busy)
		return;
	switch (field) {
	case 0: shared.count++; break;
	case 1: mmio.stat.stat_type++; break;
	case 2: mmio.stat.count++; break;
	case 3: mmio.stat.last_entered_at++; break;
	case 4: mmio.stat.last_exited_at++; break;
	case 5: mmio.stat.accumulated++; break;
	case 6: mmio.appended.client_votes++; break;
	default: assert(0);
	}
}
