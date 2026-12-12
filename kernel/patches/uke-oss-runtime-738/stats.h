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
static void rmb(void)
{
	if (++barriers <= busy)
		shared.count++;
}
