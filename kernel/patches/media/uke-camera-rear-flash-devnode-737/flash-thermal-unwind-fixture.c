/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define BIT(num) (1U << (num))
#define FIELD_PREP(mask, value) (((value) << __builtin_ctz(mask)) & (mask))
#define READ_ONCE(value) (value)
#define WRITE_ONCE(value, state) ((value) = (state))
#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define dev_dbg(...)
enum { QCOM_MVFLASH_3CH, QCOM_MVFLASH_4CH };
enum { REG_THERM_THRSH1, REG_THERM_THRSH2, REG_THERM_THRSH3, REG_STATUS2, REG_CHAN_STROBE, REG_CHAN_EN, REG_FIELDS };
enum led_brightness { LED_OFF, STEP_ONE, STEP_TWO };
enum led_mode { FLASH_MODE, TORCH_MODE };
enum led_strobe { SW_STROBE, HW_STROBE };

struct led_classdev { unsigned int max_brightness; };
struct led_classdev_flash { struct led_classdev led_cdev; };
struct qcom_flash_data {
	int lock;
	u32 total_ma, hw_type, revision;
	unsigned int r_fields[REG_FIELDS];
};
struct qcom_flash_led {
	struct led_classdev_flash flash;
	struct qcom_flash_data *flash_data;
	u32 max_torch_current_ma, current_in_use_ma;
	u8 chan_count;
	u32 flash_current_ma, flash_timeout_ms;
	const u8 *chan_id;
	bool strobe_active, uke_paired_torch;
};

static unsigned int registers[REG_FIELDS], access_count, fail_access, enable_calls;
static unsigned int current_calls, timeout_calls, module_mask, active_mask;
static bool fail_current, fail_timeout, fail_module_on, fail_module_off;
static bool fail_strobe_on, refuse_stop_after_start;
static const u8 our_channel_ids[] = {0, 3};
static const unsigned int our_channels = 1U | 8U;
static const unsigned int peer_channel = 2U;

static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static int regmap_field_read(unsigned int reg, u32 *value)
{
	if (++access_count == fail_access)
		return -EIO;
	*value = registers[reg];
	return 0;
}
static int regmap_field_write(unsigned int reg, u32 value)
{
	if (++access_count == fail_access)
		return -EIO;
	registers[reg] = value;
	return 0;
}
static struct led_classdev_flash *lcdev_to_flcdev(struct led_classdev *ld)
{
	return (struct led_classdev_flash *)ld;
}
static struct qcom_flash_led *flcdev_to_qcom_fled(struct led_classdev_flash *fl)
{
	return (struct qcom_flash_led *)fl;
}
static int set_flash_current(struct qcom_flash_led *led, u32 magnitude, enum led_mode mode)
{
	(void)led;
	(void)magnitude;
	(void)mode;
	current_calls++;
	return fail_current ? -EIO : 0;
}
static int set_flash_timeout(struct qcom_flash_led *led, u32 duration)
{
	(void)led;
	(void)duration;
	timeout_calls++;
	return fail_timeout ? -EIO : 0;
}
static int set_flash_module_en(struct qcom_flash_led *led, bool enable)
{
	(void)led;
	if (enable) {
		enable_calls++;
		module_mask |= our_channels;
		return fail_module_on ? -EIO : 0;
	}
	if (fail_module_off && (module_mask & our_channels))
		return -EIO;
	module_mask &= ~our_channels;
	return 0;
}
static int regmap_fields_write(unsigned int field, unsigned int channel, u8 value)
{
	assert(field == REG_CHAN_STROBE && (our_channels & BIT(channel)));
	assert(value & BIT(0));
	return 0;
}

static int regmap_field_update_bits(unsigned int field, u8 mask, u8 selected)
{
	assert(field == REG_CHAN_EN && mask == our_channels);
	if (selected) {
		active_mask |= mask;
		return fail_strobe_on ? -EIO : 0;
	}
	if (refuse_stop_after_start && (active_mask & mask))
		return -EIO;
	active_mask &= ~mask;
	return 0;
}

#include "production-extract.h"

static void prepare(struct qcom_flash_data *data, struct qcom_flash_led *led)
{
	*data = (struct qcom_flash_data) {
		.lock = 0, .total_ma = 50, .hw_type = QCOM_MVFLASH_4CH,
		.r_fields = { REG_THERM_THRSH1, REG_THERM_THRSH2, REG_THERM_THRSH3, REG_STATUS2,
			      REG_CHAN_STROBE, REG_CHAN_EN },
	};
	*led = (struct qcom_flash_led){
		.flash = {.led_cdev = {.max_brightness = STEP_TWO}},
		.flash_data = data,
		.max_torch_current_ma = 40, .chan_count = 2,
		.flash_current_ma = 100, .flash_timeout_ms = 100,
		.chan_id = our_channel_ids, .uke_paired_torch = true,
	};
	memcpy(registers, (unsigned int[REG_FIELDS]){9, 14, 6}, sizeof(registers));
	access_count = fail_access = enable_calls = current_calls = timeout_calls = 0;
	fail_current = fail_timeout = fail_module_on = fail_module_off = false;
	fail_strobe_on = refuse_stop_after_start = false;
	module_mask = active_mask = peer_channel;
}

static int set_brightness(struct qcom_flash_led *led, bool flash, bool on)
{
	if (flash)
		return qcom_flash_strobe_set(&led->flash, on);
	return qcom_flash_led_brightness_set(&led->flash.led_cdev, on ? STEP_ONE : LED_OFF);
}

static void require_off(const char *test, const struct qcom_flash_data *data,
			const struct qcom_flash_led *led)
{
	if (data->total_ma != 50 || led->current_in_use_ma || module_mask != peer_channel ||
	    active_mask != peer_channel) {
		fprintf(stderr, "%s: total=%u reserved=%u module_mask=%u active_mask=%u\n",
			test, data->total_ma, led->current_in_use_ma, module_mask, active_mask);
	}
	assert(data->total_ma == 50 && led->current_in_use_ma == 0);
	assert(module_mask == peer_channel && active_mask == peer_channel);
	assert(data->lock == 0);
}


static void require_strobe(struct qcom_flash_led *led, bool expected)
{
	bool actual = !expected;

	assert(qcom_flash_strobe_get(&led->flash, &actual) == 0);
	assert(actual == expected);
}

static void check_mode_readback(struct qcom_flash_data *data, struct qcom_flash_led *led)
{
	prepare(data, led);
	assert(set_brightness(led, false, true) == 0);
	assert(active_mask == (peer_channel | our_channels));
	require_strobe(led, false);
	assert(set_brightness(led, false, false) == 0);
	require_off("paired torch stop", data, led);

	assert(set_brightness(led, true, true) == 0);
	require_strobe(led, true);
	refuse_stop_after_start = true;
	assert(set_brightness(led, true, false) == -EIO);
	require_strobe(led, true);
	refuse_stop_after_start = false;
	assert(set_brightness(led, true, false) == 0);
	require_strobe(led, false);
	require_off("paired flash stop", data, led);

	prepare(data, led);
	led->uke_paired_torch = false;
	assert(set_brightness(led, false, true) == 0);
	require_strobe(led, true);
	assert(set_brightness(led, false, false) == 0);
	require_strobe(led, false);
	require_off("unchanged common torch readback", data, led);
	puts("Flash readback separates paired torch, retains ambiguous stop, preserves unpaired behavior.");
}

int main(void)
{
	struct qcom_flash_data data;
	struct qcom_flash_led led;

	check_mode_readback(&data, &led);

	for (int mode = 0; mode < 2; mode++) {
		for (unsigned int failure = 1; failure <= 7; failure++) {
			prepare(&data, &led);
			fail_access = failure;
			assert(set_brightness(&led, mode, true) == -EIO);
			assert(!current_calls && !timeout_calls && !enable_calls);
			assert(access_count >= failure);
			require_off("thermal transaction fault", &data, &led);
		}
		printf("%s: 7 thermal access faults refuse all new output\n", mode ? "flash" : "torch");
		prepare(&data, &led);
		assert(set_brightness(&led, mode, true) == 0);
		assert((active_mask & our_channels) && led.current_in_use_ma);
		assert(registers[REG_THERM_THRSH1] == 9 && registers[REG_THERM_THRSH2] == 14);
		fail_access = access_count + 1;
		assert(set_brightness(&led, mode, false) == 0);
		require_off("disable with thermal input unavailable", &data, &led);
	}

	for (int mode = 0; mode < 2; mode++) {
		for (int op = 0; op < 4; op++) {
			prepare(&data, &led);
			fail_current = op == 0;
			fail_timeout = op == 1;
			fail_module_on = op == 2;
			fail_strobe_on = op == 3;
			assert(set_brightness(&led, mode, true) == -EIO);
			require_off("failed programming with verified stop", &data, &led);
		}
		prepare(&data, &led);
		fail_strobe_on = refuse_stop_after_start = true;
		assert(set_brightness(&led, mode, true) == -EIO);
		assert(led.current_in_use_ma && data.total_ma == 50 + led.current_in_use_ma);
		assert(active_mask == (peer_channel | our_channels));
		refuse_stop_after_start = false;
		assert(set_brightness(&led, mode, false) == 0);
		require_off("stop after ambiguous strobe error", &data, &led);
		prepare(&data, &led);
		fail_strobe_on = fail_module_off = true;
		assert(set_brightness(&led, mode, true) == -EIO);
		assert(led.current_in_use_ma && data.total_ma == 50 + led.current_in_use_ma);
		assert(active_mask == peer_channel && module_mask == (peer_channel | our_channels));
		fail_module_off = false;
		assert(set_brightness(&led, mode, false) == 0);
		require_off("stop after ambiguous module error", &data, &led);
		printf("%s: four program faults release a confirmed stop, ambiguous stop keeps the budget\n",
		       mode ? "flash" : "torch");
	}
}
