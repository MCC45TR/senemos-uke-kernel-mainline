/* SPDX-License-Identifier: GPL-2.0 */
#ifndef OV_CAMERA_FRAME_INTERVAL_H
#define OV_CAMERA_FRAME_INTERVAL_H

#include <linux/gcd.h>
#include <linux/math64.h>
#include <linux/minmax.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-subdev.h>

static inline void ov_camera_interval(struct v4l2_fract *interval,
				      u32 rate, u32 line_length, u32 lines)
{
	u32 clocks = line_length * lines;
	u32 divisor = gcd(clocks, rate);

	interval->numerator = clocks / divisor;
	interval->denominator = rate / divisor;
}

/* The caller holds the sensor control handler lock. */
static inline int
ov_camera_active_interval(struct v4l2_subdev_frame_interval *fi,
			  u32 width, u32 height,
			  const struct v4l2_ctrl *pixel_rate,
			  const struct v4l2_ctrl *hblank,
			  struct v4l2_ctrl *vblank, bool set)
{
	u32 rate = *pixel_rate->p_cur.p_s64;
	u32 line_length = width + hblank->cur.val;

	if (fi->pad || fi->stream || fi->which != V4L2_SUBDEV_FORMAT_ACTIVE ||
	    !rate || !line_length)
		return -EINVAL;

	if (set) {
		u32 minimum = height + vblank->minimum;
		u32 maximum = height + vblank->maximum;
		u64 lines;
		int ret;

		if (!fi->interval.numerator || !fi->interval.denominator)
			return -EINVAL;

		lines = DIV64_U64_ROUND_UP((u64)rate * fi->interval.numerator,
					 (u64)line_length * fi->interval.denominator);
		lines = clamp_t(u64, lines, minimum, maximum);
		lines = minimum + roundup(lines - minimum, vblank->step);
		ret = __v4l2_ctrl_s_ctrl(vblank, min_t(u64, lines, maximum) - height);
		if (ret)
			return ret;
	}

	ov_camera_interval(&fi->interval, rate, line_length,
			   height + vblank->cur.val);
	return 0;
}

#endif
