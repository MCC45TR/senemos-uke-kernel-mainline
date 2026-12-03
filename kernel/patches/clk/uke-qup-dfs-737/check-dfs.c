/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((BIT((h) + 1) - 1) ^ (BIT(l) - 1))
#define kzalloc_objs(object, count) calloc(count, sizeof(object))

typedef uint32_t u32;
struct clk_hw { unsigned long rate; };
struct parent_map { u32 cfg, src; };
struct freq_tbl { unsigned long freq; u32 src, pre_div, m, n; };
struct clk_rcg2 {
	struct { struct clk_hw hw; int regmap; } clkr;
	const struct parent_map *parent_map;
	const struct freq_tbl *freq_tbl;
	u32 cmd_rcgr, hid_width, mnd_width;
};

static const struct parent_map map = { .cfg = 0, .src = 1 };
static struct clk_hw parent = { .rate = 19200000 };
static struct clk_rcg2 engine = { .parent_map = &map, .hid_width = 5, .mnd_width = 8 };
static unsigned int level, reads, fail_at, allocations_freed;

static struct clk_rcg2 *to_clk_rcg2(struct clk_hw *hw)
{
	assert(hw == &engine.clkr.hw);
	return &engine;
}

static int clk_hw_get_num_parents(struct clk_hw *hw)
{
	assert(hw == &engine.clkr.hw);
	return 1;
}

static struct clk_hw *clk_hw_get_parent_by_index(struct clk_hw *hw, int index)
{
	assert(hw == &engine.clkr.hw && index == 0);
	return &parent;
}

static unsigned long clk_hw_get_rate(struct clk_hw *hw)
{
	return hw->rate;
}

static void kfree(void *allocation)
{
	free(allocation);
	allocations_freed++;
}

static int regmap_read(int regmap, u32 reg, u32 *data);
static unsigned long calc_rate(unsigned long rate, u32 m, u32 n, u32 mode, u32 pre_div);

#include "dfs.inc"

static int regmap_read(int regmap, u32 reg, u32 *data)
{
	assert(regmap == 0);
	if (++reads == fail_at)
		return -EIO;
	if (reg == SE_CMD_DFSR_OFFSET)
		*data = (level << 1) | 1;
	else if (reg >= SE_PERF_N_DFSR(0) && reg <= SE_PERF_N_DFSR(MAX_PERF_LEVEL - 1))
		*data = 250;
	else if (reg >= SE_PERF_M_DFSR(0) && reg <= SE_PERF_M_DFSR(MAX_PERF_LEVEL - 1))
		*data = 2;
	else {
		assert(reg >= SE_PERF_DFSR(0) && reg <= SE_PERF_DFSR(MAX_PERF_LEVEL - 1));
		*data = BIT(CFG_MODE_SHIFT) | 3;
	}
	return 0;
}

static unsigned long calc_rate(unsigned long rate, u32 m, u32 n, u32 mode, u32 pre_div)
{
	assert(m == 2 && n == 7 && mode == 1 && pre_div == 3);
	return rate * m / n / 2;
}

int main(void)
{
	struct freq_tbl cached[MAX_PERF_LEVEL + 1] = {0};

	engine.freq_tbl = cached;
	for (level = 0; level < MAX_PERF_LEVEL; level++) {
		cached[level].freq = 100 + level;
		reads = 0;
		assert(clk_rcg2_dfs_recalc_rate(&engine.clkr.hw, parent.rate) == 100 + level);
		assert(reads == 1);
	}
	cached[MAX_PERF_LEVEL].freq = 999;
	for (; level < 16; level++) {
		reads = 0;
		assert(clk_rcg2_dfs_recalc_rate(&engine.clkr.hw, parent.rate) == 0);
		assert(reads == 1);
	}

	engine.freq_tbl = NULL;
	level = 0;
	reads = 0;
	assert(clk_rcg2_dfs_recalc_rate(&engine.clkr.hw, parent.rate) == parent.rate / 7);
	assert(reads == 4);
	for (fail_at = 1; fail_at <= 4; fail_at++) {
		reads = 0;
		assert(clk_rcg2_dfs_recalc_rate(&engine.clkr.hw, parent.rate) == 0);
		assert(reads == fail_at);
	}

	for (fail_at = 1; fail_at <= 3 * MAX_PERF_LEVEL; fail_at++) {
		reads = 0;
		assert(clk_rcg2_dfs_populate_freq_table(&engine) == -EIO);
		assert(reads == fail_at && !engine.freq_tbl && allocations_freed == fail_at);
	}
	fail_at = 0;
	reads = 0;
	assert(clk_rcg2_dfs_populate_freq_table(&engine) == 0);
	assert(reads == 3 * MAX_PERF_LEVEL);
	for (level = 0; level < MAX_PERF_LEVEL; level++)
		assert(engine.freq_tbl[level].freq == parent.rate / 7);
	assert(engine.freq_tbl[MAX_PERF_LEVEL].freq == 0);
	free((void *)engine.freq_tbl);
	puts("QUP DFS active levels and rate-table read failures verified");
	return 0;
}
