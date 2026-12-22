// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint64_t u64;
typedef int64_t s64;
#include "uke-ssc-dual-light.h"

#define LX(x) ((x) * 1000000LL)
#define PANEL(ms, code) (((u64)(ms) << 16) | (code))

static void routes(void)
{
	struct uke_ssc_light_pair p = {};
	s64 out;
	int i;

	assert(!uke_ssc_light_begin(&p, 1, true, false));
	assert(uke_ssc_light_update(&p, 1, 0, 1, LX(10), &out) == 1 && out == LX(10));
	for (i = 1; i <= 10000; i++) {
		assert(!uke_ssc_light_update(&p, 1, 1, i, LX(i * 10), &out));
		assert(p.last_output == LX(10));
	}
	assert(uke_ssc_light_lid(&p, true, true, &out) == 1 && out == LX(100000));
	assert(!uke_ssc_light_update(&p, 1, 0, 2, LX(42), &out));
	assert(uke_ssc_light_lid(&p, true, false, &out) == -EAGAIN);
	assert(uke_ssc_light_update(&p, 1, 0, 2, LX(42), &out) == -ESTALE);
	assert(uke_ssc_light_update(&p, 1, 0, 3, 0, &out) == 1 && out == 0);
	uke_ssc_light_end(&p);
	assert(!uke_ssc_light_begin(&p, 2, false, false));
	assert(uke_ssc_light_update(&p, 1, 0, 4, LX(7), &out) == -ESTALE);
	assert(uke_ssc_light_update(&p, 2, 1, 5, LX(80), &out) == -EAGAIN);
	assert(uke_ssc_light_update(&p, 2, 0, 6, -1, &out) == -ERANGE);
	assert(uke_ssc_light_update(&p, 2, 0, 7, LX(3), &out) == 1 && out == LX(3));
}

static void feedback(void)
{
	struct uke_front_history h = {};
	u64 a = PANEL(1, 100), b = PANEL(1200, 200);

	uke_rear_sample(&h, 1000, LX(4));
	assert(uke_front_sample(&h, 1000, a, LX(20)) == LX(20));
	assert(uke_front_sample(&h, 1300, b, LX(23)) == LX(20));
	assert(uke_front_sample(&h, 1800, b, LX(24)) == LX(20));
	assert(uke_front_sample(&h, 3500, b, LX(24)) == LX(20));
	uke_rear_sample(&h, 3520, LX(5000));
	assert(uke_front_sample(&h, 3530, b, LX(24)) == LX(20));
	for (int i = 1; i <= 10000; i++) {
		uke_rear_sample(&h, 3540, LX(i * 10));
		assert(uke_front_sample(&h, 3540, b, LX(24)) == LX(20));
	}
	assert(uke_front_sample(&h, 3600, b, LX(80)) == LX(80));
	assert(uke_front_sample(&h, 3700, b, LX(81)) == LX(80));
	assert(uke_front_sample(&h, 3800, b, 0) == LX(80));
	assert(uke_front_sample(&h, 4900, b, 0) == LX(80));
	assert(uke_front_sample(&h, 5000, b, 0) == 0);
	assert(uke_front_sample(&h, 5100, b, LX(20)) == LX(20));
	uke_rear_sample(&h, 5150, LX(8));
	uke_rear_sample(&h, 5300, LX(15));
	assert(uke_front_sample(&h, 5400, PANEL(5200, 300), LX(24)) == LX(24));
	uke_rear_sample(&h, 5500, LX(1));
	assert(uke_front_sample(&h, 5500, b, LX(2)) == LX(2));
	assert(uke_front_sample(&h, 5600, b, LX(20)) == LX(20));
	assert(uke_front_sample(&h, 5700, PANEL(100, 400), LX(24)) == LX(24));
	assert(uke_front_sample(&h, 9600, PANEL(9500, 500), LX(28)) == LX(28));
	assert(uke_front_sample(&h, 17000, b, 0) == 0);
	assert(uke_front_sample(&h, 18000, 0, INT64_MAX) == INT64_MAX);
	assert(uke_front_sample(&h, 18001, b, INT64_MAX) == INT64_MAX);
	assert(uke_front_sample(&h, 18002, b, 0) == INT64_MAX);
}

int main(void)
{
	routes();
	feedback();
	puts("Front priority, cover epochs, 10000 rear steps, panel feedback and settling passed");
}
