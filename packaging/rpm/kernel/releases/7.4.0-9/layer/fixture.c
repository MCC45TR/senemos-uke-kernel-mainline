// SPDX-License-Identifier: GPL-2.0-only
/* Run the actual paired update with two independently faultable regmaps. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ktz8866-uke-levels.h"

struct mutex { int held; };
struct device { struct ktz8866 *ktz; };
struct device_attribute;
struct regmap { unsigned int reg[22]; };
struct backlight_device {
	struct ktz8866 *ktz;
	struct { unsigned int brightness, state; } props;
	bool blank;
};
#define DEFINE_MUTEX(name) struct mutex name
#define mutex_lock(m) assert(!((m)->held++))
#define mutex_unlock(m) assert((m)->held-- == 1)
#define BL_CORE_SUSPENDED 1
#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define dev_err(...) ((void)0)
#define dev_get_drvdata(d) ((d)->ktz)
#define bl_get_data(d) ((d)->ktz)
#define backlight_is_blank(d) ((d)->blank)
#define backlight_get_brightness(d) ((d)->blank ? 0 : (d)->props.brightness)
#define is_power_of_2(n) ((n) && !((n) & ((n)-1)))
#define ilog2(n) (31 - __builtin_clz(n))
#define EXPORT_SYMBOL_GPL(name)
#define sysfs_streq(s, v) (!strcmp(s, v) || !strcmp(s, v "\n"))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define current ((struct task_struct *)&task)
static int task;
static int backlight_enable(struct backlight_device *);
static int backlight_disable(struct backlight_device *);
static int regmap_read(struct regmap *, unsigned int, unsigned int *);
static int regmap_write(struct regmap *, unsigned int, unsigned int);
static int regmap_update_bits(struct regmap *, unsigned int, unsigned int, unsigned int);
static void fsleep(unsigned int);
static int kstrtouint(const char *str, int base, unsigned int *out)
{
	char *end;
	if (*str < '0' || *str > '9')
		return -EINVAL;
	*out = strtoul(str, &end, base);
	return *end && strcmp(end, "\n") ? -EINVAL : 0;
}
#include "driver.inc"

static struct regmap maps[2];
static struct regmap *drop_off;
static unsigned int ramp_writes;
static struct ktz8866 peer = { .regmap = maps + 1, .secondary = true };
static struct ktz8866 primary = { .regmap = maps, .peer = &peer };
static struct backlight_device bd = { .ktz = &primary };
static int count, fail, accepted, lost;
static unsigned int delay, on_nibble, off_nibble, expected;

static int backlight_enable(struct backlight_device *b)
{
	b->blank = false;
	return ktz8866_uke_update_status(b);
}
static int backlight_disable(struct backlight_device *b)
{
	b->blank = true;
	return ktz8866_uke_update_status(b);
}
static unsigned int code(int i)
{
	return (maps[i].reg[BL_BRT_MSB] << 3) | (maps[i].reg[BL_BRT_LSB] & 7);
}
static int regmap_read(struct regmap *m, unsigned int reg, unsigned int *v)
{
	assert(primary.lock.held);
	if (++count == fail)
		return -EIO;
	*v = m->reg[reg];
	return 0;
}
static int regmap_write(struct regmap *m, unsigned int reg, unsigned int v)
{
	bool error = ++count == fail;
	if (reg == BL_CFG1 || reg == BL_DIMMING)
		ramp_writes++;
	assert(primary.lock.held && v <= 255);
	assert(reg == BL_EN || reg == BL_CFG1 || reg == BL_DIMMING ||
	       reg == BL_BRT_LSB || reg == BL_BRT_MSB);
	if (reg == BL_CFG1)
		assert(!((m->reg[reg]^v) & ~BIT(1)));
	if (reg == BL_EN) {
		if (drop_off == m && !(v & BL_EN_BIT)) {
			drop_off = NULL;
			return 0;
		}
		assert(!((m->reg[reg]^v) & ~BL_EN_BIT));
		if (v & BL_EN_BIT && !(m->reg[reg] & BL_EN_BIT) && !fail && !lost) {
			for (int i = 0; i < 2; ++i) {
				assert(code(i) == expected);
				assert(maps[i].reg[BL_CFG1] == (primary.wake_linear ? 0x53 : 0x51));
				assert(maps[i].reg[BL_DIMMING] == ((on_nibble << 4) | 4));
			}
		}
	}
	if ((!error || accepted) && lost != count)
		m->reg[reg] = v;
	return error ? -EIO : 0;
}
static int regmap_update_bits(struct regmap *m, unsigned int reg, unsigned int mask,
			      unsigned int v)
{
	return regmap_write(m, reg, (m->reg[reg] & ~mask) | v);
}
static void fsleep(unsigned int us)
{
	assert(!delay);
	delay = us;
	if (lost || fail)
		return;
	for (int i = 0; i < 2; ++i) {
		assert(code(i) == expected);
		assert(!(maps[i].reg[BL_EN] & BL_EN_BIT));
		assert(maps[i].reg[BL_CFG1] == 0x51);
		assert((maps[i].reg[BL_DIMMING] & 15) == off_nibble);
	}
}
static void init(unsigned int level, unsigned int wake, unsigned int sleep)
{
	assert(!primary.lock.held && !uke_panel_lock.held && !uke_panel_caller);
	memset(maps, 0, sizeof(maps));
	for (int i = 0; i < 2; ++i) {
		maps[i].reg[BL_EN] = 0x3f - i;
		maps[i].reg[BL_CFG1] = 0x53;
		maps[i].reg[BL_DIMMING] = 0x44;
		maps[i].reg[BL_BRT_LSB] = i ? 0xa0 : 0x58;
	}
	bd.props.brightness = level;
	bd.props.state = 0;
	expected = ktz8866_uke_code(level < 2 ? 2 : level);
	on_nibble = 1 + ilog2(wake);
	off_nibble = 1 + ilog2(sleep);
	primary.wake_ms = wake;
	primary.sleep_ms = sleep;
	count = fail = accepted = lost = delay = 0;
}
static void dark(void)
{
	for (int i = 0; i < 2; ++i) {
		assert(maps[i].reg[BL_EN] == 0x3fU - i);
		assert(!code(i));
		assert(maps[i].reg[BL_BRT_LSB] == (i ? 0xa0 : 0x58));
	}
	assert(!ktz8866_uke_get_brightness(&bd));
}
int main(void)
{
	struct device dev = { .ktz = &primary };
	const char *bad[] = {"0 1", "1 512", "3 32", "8", "1 1 1", "1 -1", "128256", "8 8x"};
	int ops[2] = {0}, faults = 0;
	for (unsigned int i = 0; i < ARRAY_SIZE(bad); ++i)
		assert(uke_fade_ms_store(&dev, NULL, bad[i], strlen(bad[i])) < 0);
	assert(uke_fade_ms_store(&dev, NULL, "1 1\0x", 5) < 0);
	primary.wake_linear = true;
	for (unsigned int w = 1; w <= 256; w *= 2) {
		for (unsigned int s = 1; s <= 256; s *= 2) {
			char input[12];
			int n = snprintf(input, sizeof(input), "%u %u\n", w, s);
			assert(uke_fade_ms_store(&dev, NULL, input, n) == n);
			assert(primary.wake_ms == w && primary.sleep_ms == s);
			for (unsigned int level = 0; level <= 2047; level++) {
				init(level, w, s);
				assert(!ktz8866_uke_panel_power(&bd, true));
				ops[1] = count;
				assert(!delay && primary.last_wake_ms == w);
				assert(ktz8866_uke_get_brightness(&bd) >= (int)level);
				count = 0;
				assert(!ktz8866_uke_panel_power(&bd, false));
				ops[0] = count;
				assert(delay == (s + 2) * 1000 && primary.last_sleep_ms == s);
				assert(bd.props.brightness == (level < 2 ? 2 : level));
				dark();
				assert(!ktz8866_uke_panel_power(&bd, false));
				assert((maps[0].reg[BL_DIMMING] & 15) == 4);
			}
		}
	}
	for (int on = 0; on <= 1; ++on)
		for (int n = 1; n <= ops[on]; ++n)
			for (int hit = 0; hit < 2; ++hit) {
				init(900, 128, 256);
				if (!on)
					assert(!ktz8866_uke_panel_power(&bd, true));
				count = 0;
				fail = n;
				accepted = hit;
				assert(ktz8866_uke_panel_power(&bd, on) < 0);
				assert(!backlight_disable(&bd));
				dark();
				faults++;
			}
	init(111, 128, 256);
	maps[1].reg[BL_CFG1] ^= 1;
	assert(ktz8866_uke_panel_power(&bd, true) < 0);
	dark();
	init(111, 128, 256);
	lost = 12;
	assert(ktz8866_uke_panel_power(&bd, true) < 0);
	dark();
	init(42, 8, 8);
	assert(!ktz8866_uke_panel_power(&bd, true));
	assert(!backlight_disable(&bd) && !delay);
	dark();
	/* Back-to-back transitions and a preference change while already lit. */
	for (unsigned int i = 0; i < 64; ++i) {
		unsigned int w = 1U << (i % 9), s = 1U << ((i + 4) % 9);
		unsigned int wakes = primary.wakes, sleeps = primary.sleeps;
		char input[12];
		int n = snprintf(input, sizeof(input), "%u %u\n", s, w);

		init(1433, w, s);
		assert(!ktz8866_uke_panel_power(&bd, true));
		count = 0;
		assert(uke_fade_ms_store(&dev, NULL, input, n) == n && count == 0);
		assert(!ktz8866_uke_panel_power(&bd, true));
		assert(primary.wakes == wakes + 1 && primary.last_wake_ms == w);
		off_nibble = 1 + ilog2(w);
		assert(!ktz8866_uke_panel_power(&bd, false));
		assert(delay == (w + 2) * 1000 && primary.sleeps == sleeps + 1);
		dark();
		bd.props.brightness = i + 17;
		expected = ktz8866_uke_code(i + 17);
		on_nibble = 1 + ilog2(s);
		delay = 0;
		assert(!ktz8866_uke_panel_power(&bd, true));
		assert(primary.wakes == wakes + 2 && primary.last_wake_ms == s);
		assert(!delay && code(0) == expected && code(1) == expected);
		assert(!backlight_disable(&bd));
		dark();
	}
	/* A chip can acknowledge a disable but retain the previous enable.
	 * A later zero write must not mask this failure in the counters.
	 */
	for (int i = 0; i < 2; ++i) {
		unsigned int sleeps = primary.sleeps, errors = primary.fade_errors;

		init(1433, 128, 256);
		assert(!ktz8866_uke_panel_power(&bd, true));
		drop_off = &maps[i];
		assert(ktz8866_uke_panel_power(&bd, false) == -EIO);
		assert(!drop_off && !delay);
		assert(primary.sleeps == sleeps && primary.fade_errors == errors + 1);
		dark();
	}
	/* Selecting the next curve cannot change the active pair. */
	init(1300, 128, 256);
	assert(uke_wake_curve_store(&dev, NULL, "log", 3) == -EINVAL);
	assert(uke_wake_curve_store(&dev, NULL, "linear\0x", 8) == -EINVAL);
	assert(uke_wake_curve_store(&dev, NULL, "linear\n", 7) == 7);
	assert(!count && primary.wake_linear);
	assert(!ktz8866_uke_panel_power(&bd, true));
	count = 0;
	assert(uke_wake_curve_store(&dev, NULL, "exponential", 11) == 11);
	assert(!count && !primary.wake_linear);
	assert(maps[0].reg[BL_CFG1] == 0x53 && maps[1].reg[BL_CFG1] == 0x53);
	assert(!ktz8866_uke_panel_power(&bd, false));
	dark();
	delay = 0;
	assert(!ktz8866_uke_panel_power(&bd, true));
	assert(maps[0].reg[BL_CFG1] == 0x51 && maps[1].reg[BL_CFG1] == 0x51);
	assert(!ktz8866_uke_panel_power(&bd, false));
	dark();
	/* Reusing the same timing must not reprogram the ramps. */
	init(22, 8, 8);
	assert(!ktz8866_uke_panel_power(&bd, true));
	assert(!ktz8866_uke_panel_power(&bd, false));
	delay = 0;
	ramp_writes = 0;
	assert(!ktz8866_uke_panel_power(&bd, true));
	assert(!ktz8866_uke_panel_power(&bd, false));
	assert(delay == 10000 && ramp_writes == 0);
	dark();
	/* Miss a disable when neither side needed timing changes. */
	assert(!ktz8866_uke_panel_power(&bd, true));
	delay = 0;
	drop_off = maps + 1;
	assert(ktz8866_uke_panel_power(&bd, false) == -EIO);
	assert(!delay && !drop_off && ramp_writes == 0);
	dark();
	printf("PASS both wake curves, 81 timing pairs x 2048 levels, %d I/O faults, 64 reversals, three lost disable edges, timing reuse, mode mismatch, urgent and duplicate blank\n", faults);
}
