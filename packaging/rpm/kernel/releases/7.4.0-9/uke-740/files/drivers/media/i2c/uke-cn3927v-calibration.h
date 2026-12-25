/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_CN3927V_CALIBRATION_H
#define UKE_CN3927V_CALIBRATION_H

#include <linux/errno.h>
#include <linux/types.h>
#include <linux/unaligned.h>

#define UKE_CN3927V_DAC_MAX 1023
#define UKE_CN3927V_AF_CELL_SIZE 29
#define UKE_CN3927V_PARK_WAIT_US 13000

struct uke_cn3927v_focus {
	u16 infinity;
	u16 macro;
};

/* The fitted OFILM EEPROM cell begins at byte 39 and includes its checksum. */
static int uke_cn3927v_read_focus(const u8 *cell, size_t len,
				  struct uke_cn3927v_focus *focus)
{
	struct uke_cn3927v_focus decoded;
	unsigned int checksum = 0;
	unsigned int i;

	if (len != UKE_CN3927V_AF_CELL_SIZE || cell[0] != 1)
		return -EINVAL;

	for (i = 1; i < len - 1; i++)
		checksum += cell[i];
	if (cell[len - 1] != checksum % 255 + 1)
		return -EBADMSG;

	decoded.macro = get_unaligned_be16(cell + 6);
	decoded.infinity = get_unaligned_be16(cell + 10);
	if (decoded.macro > UKE_CN3927V_DAC_MAX ||
	    decoded.infinity > UKE_CN3927V_DAC_MAX ||
	    decoded.macro == decoded.infinity)
		return -ERANGE;

	*focus = decoded;
	return 0;
}

static bool uke_cn3927v_should_park(u16 position, u16 middle)
{
	return position > middle + 10;
}

/* The threshold admits the trajectory once. Subsequent steps descend to 0–10. */
static u16 uke_cn3927v_park_next(u16 position)
{
	if (position >= 51)
		return position - 50;
	if (position > 10)
		return position - 10;
	return position;
}

#endif
