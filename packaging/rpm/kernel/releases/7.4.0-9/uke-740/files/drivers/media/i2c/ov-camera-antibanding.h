/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __OV_CAMERA_ANTIBANDING_H
#define __OV_CAMERA_ANTIBANDING_H

#include <linux/math64.h>
#include <linux/types.h>
#include <linux/v4l2-controls.h>

static inline u32 ov_camera_antibanding_optical_hz(u32 mode)
{
	switch (mode) {
	case V4L2_CID_POWER_LINE_FREQUENCY_50HZ:
		return 100;
	case V4L2_CID_POWER_LINE_FREQUENCY_60HZ:
		return 120;
	default:
		return 0;
	}
}

static inline u32 ov_camera_antibanding_lines(u32 exposure, u32 pixel_rate,
					      u32 line_length, u32 optical_hz)
{
	u32 clocks;
	u64 cycles, limit;

	if ((optical_hz != 100 && optical_hz != 120) || !line_length ||
	    line_length > pixel_rate / optical_hz)
		return exposure;

	clocks = line_length * optical_hz;
	/* Allow the nearest integer line without ever raising the request. */
	limit = (u64)exposure * clocks + (clocks - 1) / 2;
	cycles = div_u64(limit, pixel_rate);
	if (!cycles)
		return exposure;

	return div_u64(cycles * pixel_rate + clocks / 2, clocks);
}

#endif
