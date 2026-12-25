/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_CN3927V_TRANSPORT_H
#define UKE_CN3927V_TRANSPORT_H

#include <linux/delay.h>
#include <linux/regmap.h>
#include <linux/types.h>

#include "uke-cn3927v-calibration.h"

#define CN3927V_CONTROL		0x02
#define CN3927V_DAC		0x03
#define CN3927V_STATUS		0x05
#define CN3927V_STATUS_BUSY	BIT(0)
#define CN3927V_SAC_CONFIG	0x06
#define CN3927V_SAC_PRESCALE	0x07
#define CN3927V_SAC_TIME	0x08
#define CN3927V_ADVANCED_MODE	0xed

static int uke_cn3927v_initialize(struct regmap *map)
{
	/* Exact advanced-mode sequence from the fitted OEM actuator profile. */
	const struct reg_sequence init[] = {
		{ CN3927V_ADVANCED_MODE, 0xab, 100 },
		{ CN3927V_CONTROL, 1, 0 },
		{ CN3927V_CONTROL, 0, 0 },
		{ CN3927V_SAC_CONFIG, 0x84, 100 },
		{ CN3927V_SAC_PRESCALE, 0x01, 100 },
		{ CN3927V_SAC_TIME, 0x55, 100 },
	};
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(init); i++) {
		ret = regmap_write(map, init[i].reg, init[i].def);
		if (ret)
			return ret;
		if (init[i].delay_us)
			usleep_range(init[i].delay_us, init[i].delay_us + 25);
	}
	return 0;
}

static int uke_cn3927v_read_position(struct regmap *map, u16 *position)
{
	u8 bytes[2];
	u16 value;
	int ret;

	ret = regmap_bulk_read(map, CN3927V_DAC, bytes, sizeof(bytes));
	if (ret)
		return ret;

	value = get_unaligned_be16(bytes);
	if (value > UKE_CN3927V_DAC_MAX)
		return -EIO;

	*position = value;
	return 0;
}

static int uke_cn3927v_set_position(struct regmap *map, u16 position)
{
	unsigned int status;
	u8 bytes[2];
	int ret;

	if (position > UKE_CN3927V_DAC_MAX)
		return -ERANGE;

	ret = regmap_read_poll_timeout(map, CN3927V_STATUS, status,
				      !(status & CN3927V_STATUS_BUSY), 1000, 10000);
	if (ret)
		return ret;

	put_unaligned_be16(position, bytes);
	return regmap_bulk_write(map, CN3927V_DAC, bytes, sizeof(bytes));
}

static int uke_cn3927v_park(struct regmap *map, u16 middle)
{
	u16 position;
	int ret;

	if (middle > UKE_CN3927V_DAC_MAX)
		return -ERANGE;

	ret = uke_cn3927v_read_position(map, &position);
	if (ret || !uke_cn3927v_should_park(position, middle))
		return ret;

	while (position > 10) {
		position = uke_cn3927v_park_next(position);
		ret = uke_cn3927v_set_position(map, position);
		if (ret)
			return ret;
		usleep_range(UKE_CN3927V_PARK_WAIT_US, UKE_CN3927V_PARK_WAIT_US + 500);
	}
	return 0;
}

#endif
