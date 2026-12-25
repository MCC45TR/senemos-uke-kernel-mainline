// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2021 Intel Corporation.

#include <linux/acpi.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/nvmem-provider.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/sysfs.h>
#include <media/v4l2-common.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fwnode.h>

#include "ov-camera-frame-interval.h"

#if IS_BUILTIN(CONFIG_VIDEO_OV13B10) && IS_BUILTIN(CONFIG_SM_CAMCC_7675)
#include "uke-rear-camera-resources.h"
#define OV13B10_UKE
#include "ov-camera-antibanding.h"
#endif
#if defined(OV13B10_UKE) && IS_ENABLED(CONFIG_UKE_CAMERA_FLICKER)
#include <media/uke-camera-flicker.h>
#define OV13B10_UKE_FLICKER
#endif

#define OV13B10_REG_VALUE_08BIT		1
#define OV13B10_REG_VALUE_16BIT		2
#define OV13B10_REG_VALUE_24BIT		3

#define OV13B10_REG_MODE_SELECT		0x0100
#define OV13B10_MODE_STANDBY		0x00
#define OV13B10_MODE_STREAMING		0x01

#define OV13B10_REG_SOFTWARE_RST	0x0103
#define OV13B10_SOFTWARE_RST		0x01

/* Chip ID */
#define OV13B10_REG_CHIP_ID		0x300a
#define OV13B10_CHIP_ID			0x560d42

/* V_TIMING internal */
#define OV13B10_REG_VTS			0x380e
#define OV13B10_VTS_30FPS		0x0c7c
#define OV13B10_VTS_60FPS		0x063e
#define OV13B10_VTS_120FPS		0x0320
#define OV13B10_VTS_MAX			0x7fff
/* Fitted 720p timing: ceil(448 MHz / (4664 clocks/line * 30 Hz)). */
#define OV13B10_UKE_VTS_720P_30FPS	3202

/* Exposure control */
#define OV13B10_REG_EXPOSURE		0x3500
#define OV13B10_EXPOSURE_MIN		4
#define OV13B10_EXPOSURE_STEP		1
#define OV13B10_EXPOSURE_DEFAULT	0x40

/* Analog gain control */
#define OV13B10_REG_ANALOG_GAIN		0x3508
#define OV13B10_ANA_GAIN_MIN		0x80
#define OV13B10_ANA_GAIN_MAX		0x07c0
#define OV13B10_ANA_GAIN_STEP		1
#define OV13B10_ANA_GAIN_DEFAULT	0x80

/* Digital gain control */
#define OV13B10_REG_DGTL_GAIN_H		0x350a
#define OV13B10_REG_DGTL_GAIN_M		0x350b
#define OV13B10_REG_DGTL_GAIN_L		0x350c

#define OV13B10_DGTL_GAIN_MIN		1024	     /* Min = 1 X */
#define OV13B10_DGTL_GAIN_MAX		(4096 - 1)   /* Max = 4 X */
#define OV13B10_DGTL_GAIN_DEFAULT	2560	     /* Default gain = 2.5 X */
#define OV13B10_DGTL_GAIN_STEP		1	     /* Each step = 1/1024 */

#define OV13B10_DGTL_GAIN_L_SHIFT	6
#define OV13B10_DGTL_GAIN_L_MASK	0x3
#define OV13B10_DGTL_GAIN_M_SHIFT	2
#define OV13B10_DGTL_GAIN_M_MASK	0xff
#define OV13B10_DGTL_GAIN_H_SHIFT	10
#define OV13B10_DGTL_GAIN_H_MASK	0x3

/* Test Pattern Control */
#define OV13B10_REG_TEST_PATTERN	0x5080
#define OV13B10_TEST_PATTERN_ENABLE	BIT(7)
#define OV13B10_TEST_PATTERN_MASK	0xf3
#define OV13B10_TEST_PATTERN_BAR_SHIFT	2

/* Flip Control */
#define OV13B10_REG_FORMAT1		0x3820
#define OV13B10_REG_FORMAT2		0x3821

/* Horizontal Window Offset */
#define OV13B10_REG_H_WIN_OFFSET	0x3811

/* Vertical Window Offset */
#define OV13B10_REG_V_WIN_OFFSET	0x3813

struct ov13b10_reg {
	u16 address;
	u8 val;
};

struct ov13b10_reg_list {
	u32 num_of_regs;
	const struct ov13b10_reg *regs;
};

/* Link frequency config */
struct ov13b10_link_freq_config {
	u64 link_freq;

	/* registers for this link frequency */
	struct ov13b10_reg_list reg_list;
};

/* Mode : resolution and related config&values */
struct ov13b10_mode {
	/* Frame width */
	u32 width;
	/* Frame height */
	u32 height;

	/* V-timing */
	u32 vts_def;
	u32 vts_min;

	/* Index of Link frequency config to be used */
	u32 link_freq_index;

	/* Pixels per line in current mode */
	u32 ppl;

	/* Default register values */
	struct ov13b10_reg_list reg_list;

	/* Optional geometry overrides to apply after the default list */
	struct ov13b10_reg_list crop_regs;
	bool hflip_keep_window_offset;
};

/* 4208x3120 needs 1120Mbps/lane, 4 lanes */
static const struct ov13b10_reg mipi_data_rate_1120mbps[] = {
	{0x0103, 0x01},
	{0x0303, 0x04},
	{0x0305, 0xaf},
	{0x0321, 0x00},
	{0x0323, 0x04},
	{0x0324, 0x01},
	{0x0325, 0xa4},
	{0x0326, 0x81},
	{0x0327, 0x04},
	{0x3012, 0x07},
	{0x3013, 0x32},
	{0x3107, 0x23},
	{0x3501, 0x0c},
	{0x3502, 0x10},
	{0x3504, 0x08},
	{0x3508, 0x07},
	{0x3509, 0xc0},
	{0x3600, 0x16},
	{0x3601, 0x54},
	{0x3612, 0x4e},
	{0x3620, 0x00},
	{0x3621, 0x68},
	{0x3622, 0x66},
	{0x3623, 0x03},
	{0x3662, 0x92},
	{0x3666, 0xbb},
	{0x3667, 0x44},
	{0x366e, 0xff},
	{0x366f, 0xf3},
	{0x3675, 0x44},
	{0x3676, 0x00},
	{0x367f, 0xe9},
	{0x3681, 0x32},
	{0x3682, 0x1f},
	{0x3683, 0x0b},
	{0x3684, 0x0b},
	{0x3704, 0x0f},
	{0x3706, 0x40},
	{0x3708, 0x3b},
	{0x3709, 0x72},
	{0x370b, 0xa2},
	{0x3714, 0x24},
	{0x371a, 0x3e},
	{0x3725, 0x42},
	{0x3739, 0x12},
	{0x3767, 0x00},
	{0x377a, 0x0d},
	{0x3789, 0x18},
	{0x3790, 0x40},
	{0x3791, 0xa2},
	{0x37c2, 0x04},
	{0x37c3, 0xf1},
	{0x37d9, 0x0c},
	{0x37da, 0x02},
	{0x37dc, 0x02},
	{0x37e1, 0x04},
	{0x37e2, 0x0a},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x10},
	{0x3809, 0x70},
	{0x380a, 0x0c},
	{0x380b, 0x30},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x0c},
	{0x380f, 0x7c},
	{0x3811, 0x0f},
	{0x3813, 0x09},
	{0x3814, 0x01},
	{0x3815, 0x01},
	{0x3816, 0x01},
	{0x3817, 0x01},
	{0x381f, 0x08},
	{0x3820, 0x88},
	{0x3821, 0x00},
	{0x3822, 0x14},
	{0x382e, 0xe6},
	{0x3c80, 0x00},
	{0x3c87, 0x01},
	{0x3c8c, 0x19},
	{0x3c8d, 0x1c},
	{0x3ca0, 0x00},
	{0x3ca1, 0x00},
	{0x3ca2, 0x00},
	{0x3ca3, 0x00},
	{0x3ca4, 0x50},
	{0x3ca5, 0x11},
	{0x3ca6, 0x01},
	{0x3ca7, 0x00},
	{0x3ca8, 0x00},
	{0x4008, 0x02},
	{0x4009, 0x0f},
	{0x400a, 0x01},
	{0x400b, 0x19},
	{0x4011, 0x21},
	{0x4017, 0x08},
	{0x4019, 0x04},
	{0x401a, 0x58},
	{0x4032, 0x1e},
	{0x4050, 0x02},
	{0x4051, 0x09},
	{0x405e, 0x00},
	{0x4066, 0x02},
	{0x4501, 0x00},
	{0x4502, 0x10},
	{0x4505, 0x00},
	{0x4800, 0x64},
	{0x481b, 0x3e},
	{0x481f, 0x30},
	{0x4825, 0x34},
	{0x4837, 0x0e},
	{0x484b, 0x01},
	{0x4883, 0x02},
	{0x5000, 0xff},
	{0x5001, 0x0f},
	{0x5045, 0x20},
	{0x5046, 0x20},
	{0x5047, 0xa4},
	{0x5048, 0x20},
	{0x5049, 0xa4},
};

static const struct ov13b10_reg mode_4208x3120_regs[] = {
	{0x0305, 0xaf},
	{0x3501, 0x0c},
	{0x3662, 0x92},
	{0x3714, 0x24},
	{0x3739, 0x12},
	{0x37c2, 0x04},
	{0x37d9, 0x0c},
	{0x37e2, 0x0a},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x10},
	{0x3809, 0x70},
	{0x380a, 0x0c},
	{0x380b, 0x30},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x0c},
	{0x380f, 0x7c},
	{0x3810, 0x00},
	{0x3811, 0x0f},
	{0x3812, 0x00},
	{0x3813, 0x09},
	{0x3814, 0x01},
	{0x3816, 0x01},
	{0x3820, 0x88},
	{0x3c8c, 0x19},
	{0x4008, 0x02},
	{0x4009, 0x0f},
	{0x4050, 0x02},
	{0x4051, 0x09},
	{0x4501, 0x00},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xff},
	{0x5001, 0x0f},
};

/* The fitted 4208x2352 window changes only these full-mode fields. */
static const struct ov13b10_reg uke_mode_4208x2352_crop_regs[] = {
	{0x3802, 0x01},
	{0x3803, 0x88},
	{0x3806, 0x0a},
	{0x3807, 0xc7},
	{0x380a, 0x09},
};

static const struct ov13b10_reg mode_4160x3120_regs[] = {
	{0x0305, 0xaf},
	{0x3501, 0x0c},
	{0x3662, 0x92},
	{0x3714, 0x24},
	{0x3739, 0x12},
	{0x37c2, 0x04},
	{0x37d9, 0x0c},
	{0x37e2, 0x0a},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x10},
	{0x3809, 0x40},
	{0x380a, 0x0c},
	{0x380b, 0x30},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x0c},
	{0x380f, 0x7c},
	{0x3810, 0x00},
	{0x3811, 0x27},
	{0x3812, 0x00},
	{0x3813, 0x09},
	{0x3814, 0x01},
	{0x3816, 0x01},
	{0x3820, 0x88},
	{0x3c8c, 0x19},
	{0x4008, 0x02},
	{0x4009, 0x0f},
	{0x4050, 0x02},
	{0x4051, 0x09},
	{0x4501, 0x00},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xff},
	{0x5001, 0x0f},
};

static const struct ov13b10_reg mode_4160x2340_regs[] = {
	{0x0305, 0xaf},
	{0x3501, 0x0c},
	{0x3662, 0x92},
	{0x3714, 0x24},
	{0x3739, 0x12},
	{0x37c2, 0x04},
	{0x37d9, 0x0c},
	{0x37e2, 0x0a},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x10},
	{0x3809, 0x40},
	{0x380a, 0x09},
	{0x380b, 0x24},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x0c},
	{0x380f, 0x7c},
	{0x3810, 0x00},
	{0x3811, 0x27},
	{0x3812, 0x01},
	{0x3813, 0x8f},
	{0x3814, 0x01},
	{0x3816, 0x01},
	{0x3820, 0x88},
	{0x3c8c, 0x19},
	{0x4008, 0x02},
	{0x4009, 0x0f},
	{0x4050, 0x02},
	{0x4051, 0x09},
	{0x4501, 0x00},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xff},
	{0x5001, 0x0f},
};

static const struct ov13b10_reg mode_2104x1560_regs[] = {
	{0x0305, 0xaf},
	{0x3501, 0x06},
	{0x3662, 0x88},
	{0x3714, 0x28},
	{0x3739, 0x10},
	{0x37c2, 0x14},
	{0x37d9, 0x06},
	{0x37e2, 0x0c},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x08},
	{0x3809, 0x38},
	{0x380a, 0x06},
	{0x380b, 0x18},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x06},
	{0x380f, 0x3e},
	{0x3810, 0x00},
	{0x3811, 0x07},
	{0x3812, 0x00},
	{0x3813, 0x05},
	{0x3814, 0x03},
	{0x3816, 0x03},
	{0x3820, 0x8b},
	{0x3c8c, 0x18},
	{0x4008, 0x00},
	{0x4009, 0x05},
	{0x4050, 0x00},
	{0x4051, 0x05},
	{0x4501, 0x08},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xfd},
	{0x5001, 0x0d},
};

/*
 * Use the fitted binned window and 563.2 Mbit/s per lane. Keep the native
 * binned orientation and vertical offset parity for the fixed GRBG code.
 */
static const struct ov13b10_reg uke_mode_2104x1184_regs[] = {
	{0x0305, 0x58},
	/* The fitted init sets this divider before the binned mode. */
	{0x0323, 0x02},
	{0x0325, 0x1a},
	{0x3501, 0x06},
	{0x3502, 0x10},
	{0x3662, 0x88},
	{0x3714, 0x28},
	{0x371a, 0x3e},
	{0x3739, 0x10},
	{0x37c2, 0x14},
	{0x37d9, 0x06},
	{0x37e2, 0x0c},
	{0x37e4, 0x00},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x01},
	{0x3803, 0x78},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0a},
	{0x3807, 0xd7},
	{0x3808, 0x08},
	{0x3809, 0x38},
	{0x380a, 0x04},
	{0x380b, 0xa0},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x06},
	{0x380f, 0x3e},
	{0x3810, 0x00},
	{0x3811, 0x07},
	{0x3812, 0x00},
	{0x3813, 0x07},
	{0x3814, 0x03},
	{0x3815, 0x01},
	{0x3816, 0x03},
	{0x3817, 0x01},
	{0x3820, 0x8b},
	{0x3c8c, 0x18},
	{0x4008, 0x00},
	{0x4009, 0x05},
	{0x4050, 0x00},
	{0x4051, 0x05},
	{0x4501, 0x08},
	{0x4505, 0x04},
	{0x4837, 0x1d},
	{0x5000, 0xff},
	{0x5001, 0x0f},
	{0x0327, 0x04},
	{0x3621, 0x68},
	{0x3622, 0x66},
	{0x3623, 0x03},
	{0x3f02, 0x0f},
	{0x3f03, 0x00},
	{0x37c5, 0x01},
	{0x4500, 0x4a},
	{0x4501, 0x0c},
};

static const struct ov13b10_reg mode_2080x1170_regs[] = {
	{0x0305, 0xaf},
	{0x3501, 0x06},
	{0x3662, 0x88},
	{0x3714, 0x28},
	{0x3739, 0x10},
	{0x37c2, 0x14},
	{0x37d9, 0x06},
	{0x37e2, 0x0c},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x08},
	{0x3809, 0x20},
	{0x380a, 0x04},
	{0x380b, 0x92},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x06},
	{0x380f, 0x3e},
	{0x3810, 0x00},
	{0x3811, 0x13},
	{0x3812, 0x00},
	{0x3813, 0xc9},
	{0x3814, 0x03},
	{0x3816, 0x03},
	{0x3820, 0x8b},
	{0x3c8c, 0x18},
	{0x4008, 0x00},
	{0x4009, 0x05},
	{0x4050, 0x00},
	{0x4051, 0x05},
	{0x4501, 0x08},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xfd},
	{0x5001, 0x0d},
};

static const struct ov13b10_reg mode_1364x768_120fps_regs[] = {
	{0x0305, 0xaf},
	{0x3011, 0x7c},
	{0x3501, 0x03},
	{0x3502, 0x00},
	{0x3662, 0x88},
	{0x3714, 0x28},
	{0x3739, 0x10},
	{0x37c2, 0x14},
	{0x37d9, 0x06},
	{0x37e2, 0x0c},
	{0x37e4, 0x00},
	{0x3800, 0x02},
	{0x3801, 0xe4},
	{0x3802, 0x03},
	{0x3803, 0x48},
	{0x3804, 0x0d},
	{0x3805, 0xab},
	{0x3806, 0x09},
	{0x3807, 0x60},
	{0x3808, 0x05},
	{0x3809, 0x54},
	{0x380a, 0x03},
	{0x380b, 0x00},
	{0x380c, 0x04},
	{0x380d, 0x8e},
	{0x380e, 0x03},
	{0x380f, 0x20},
	{0x3811, 0x07},
	{0x3813, 0x07},
	{0x3814, 0x03},
	{0x3816, 0x03},
	{0x3820, 0x8b},
	{0x3c8c, 0x18},
	{0x4008, 0x00},
	{0x4009, 0x05},
	{0x4050, 0x00},
	{0x4051, 0x05},
	{0x4501, 0x08},
	{0x4505, 0x04},
	{0x5000, 0xfd},
	{0x5001, 0x0d},
};

static const struct ov13b10_reg mode_2lanes_2104x1560_60fps_regs[] = {
	{0x3016, 0x32},
	{0x3106, 0x29},
	{0x0305, 0xaf},
	{0x3501, 0x06},
	{0x3662, 0x88},
	{0x3714, 0x28},
	{0x3739, 0x10},
	{0x37c2, 0x14},
	{0x37d9, 0x06},
	{0x37e2, 0x0c},
	{0x3800, 0x00},
	{0x3801, 0x00},
	{0x3802, 0x00},
	{0x3803, 0x08},
	{0x3804, 0x10},
	{0x3805, 0x8f},
	{0x3806, 0x0c},
	{0x3807, 0x47},
	{0x3808, 0x08},
	{0x3809, 0x38},
	{0x380a, 0x06},
	{0x380b, 0x18},
	{0x380c, 0x04},
	{0x380d, 0x98},
	{0x380e, 0x06},
	{0x380f, 0x3e},
	{0x3810, 0x00},
	{0x3811, 0x07},
	{0x3812, 0x00},
	{0x3813, 0x05},
	{0x3814, 0x03},
	{0x3816, 0x03},
	{0x3820, 0x8b},
	{0x3c8c, 0x18},
	{0x4008, 0x00},
	{0x4009, 0x05},
	{0x4050, 0x00},
	{0x4051, 0x05},
	{0x4501, 0x08},
	{0x4505, 0x00},
	{0x4837, 0x0e},
	{0x5000, 0xfd},
	{0x5001, 0x0d},
};

static const char * const ov13b10_test_pattern_menu[] = {
	"Disabled",
	"Vertical Color Bar Type 1",
	"Vertical Color Bar Type 2",
	"Vertical Color Bar Type 3",
	"Vertical Color Bar Type 4"
};

/* Configurations for supported link frequencies */
#define OV13B10_LINK_FREQ_560MHZ	560000000ULL
#define OV13B10_LINK_FREQ_281_6MHZ	281600000ULL
#define OV13B10_LINK_FREQ_INDEX_0	0
#define OV13B10_LINK_FREQ_INDEX_1	1

#define OV13B10_EXT_CLK			19200000
#define OV13B10_4_DATA_LANES		4
#define OV13B10_2_DATA_LANES		2

/*
 * pixel_rate = data_rate * nr_of_lanes / bits_per_pixel
 * data_rate => link_freq * 2; number of lanes => 4 or 2; bits per pixel => 10
 */
static u64 link_freq_to_pixel_rate(u64 f, u8 lanes)
{
	f *= 2 * lanes;
	do_div(f, 10);

	return f;
}

/* Menu items for LINK_FREQ V4L2 control */
static const s64 link_freq_menu_items[] = {
	OV13B10_LINK_FREQ_560MHZ,
	OV13B10_LINK_FREQ_281_6MHZ,
};

/* Link frequency configs */
static const struct ov13b10_link_freq_config
			link_freq_configs[] = {
	{
		.link_freq = OV13B10_LINK_FREQ_560MHZ,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mipi_data_rate_1120mbps),
			.regs = mipi_data_rate_1120mbps,
		}
	},
	{
		.link_freq = OV13B10_LINK_FREQ_281_6MHZ,
		/* The fitted mode overrides the PLL and MIPI period in standby. */
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mipi_data_rate_1120mbps),
			.regs = mipi_data_rate_1120mbps,
		},
	},
};

/* Mode configs */
static const struct ov13b10_mode supported_4_lanes_modes[] = {
	/* 4 data lanes */
	{
		.width = 4208,
		.height = 3120,
		.vts_def = OV13B10_VTS_30FPS,
		.vts_min = OV13B10_VTS_30FPS,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_4208x3120_regs),
			.regs = mode_4208x3120_regs,
		},
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
	},
	{
		.width = 4160,
		.height = 3120,
		.vts_def = OV13B10_VTS_30FPS,
		.vts_min = OV13B10_VTS_30FPS,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_4160x3120_regs),
			.regs = mode_4160x3120_regs,
		},
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
	},
	{
		.width = 4160,
		.height = 2340,
		.vts_def = OV13B10_VTS_30FPS,
		.vts_min = OV13B10_VTS_30FPS,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_4160x2340_regs),
			.regs = mode_4160x2340_regs,
		},
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
	},
	{
		.width = 2104,
		.height = 1560,
		.vts_def = OV13B10_VTS_60FPS,
		.vts_min = OV13B10_VTS_60FPS,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_2104x1560_regs),
			.regs = mode_2104x1560_regs,
		},
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
	},
	{
		.width = 2080,
		.height = 1170,
		.vts_def = OV13B10_VTS_60FPS,
		.vts_min = OV13B10_VTS_60FPS,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_2080x1170_regs),
			.regs = mode_2080x1170_regs,
		},
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
	},
	{
		.width = 1364,
		.height = 768,
		.vts_def = OV13B10_VTS_120FPS,
		.vts_min = OV13B10_VTS_120FPS,
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
		.ppl = 4664,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_1364x768_120fps_regs),
			.regs = mode_1364x768_120fps_regs,
		},
	},
	/* Uke only. Keep the fitted modes at the end of the list. */
	{
		.width = 4208,
		.height = 2352,
		.vts_def = OV13B10_VTS_30FPS,
		.vts_min = OV13B10_VTS_30FPS,
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
		.ppl = 4704,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(mode_4208x3120_regs),
			.regs = mode_4208x3120_regs,
		},
		.crop_regs = {
			.num_of_regs = ARRAY_SIZE(uke_mode_4208x2352_crop_regs),
			.regs = uke_mode_4208x2352_crop_regs,
		},
	},
	{
		.width = 2104,
		.height = 1184,
		.vts_def = OV13B10_VTS_60FPS,
		.vts_min = OV13B10_VTS_60FPS,
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_1,
		.ppl = 2352,
		.hflip_keep_window_offset = true,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(uke_mode_2104x1184_regs),
			.regs = uke_mode_2104x1184_regs,
		},
	},
};

static const struct ov13b10_mode supported_2_lanes_modes[] = {
	/* 2 data lanes */
	{
		.width = 2104,
		.height = 1560,
		.vts_def = OV13B10_VTS_60FPS,
		.vts_min = OV13B10_VTS_60FPS,
		.link_freq_index = OV13B10_LINK_FREQ_INDEX_0,
		.ppl = 2352,
		.reg_list = {
			.num_of_regs =
				ARRAY_SIZE(mode_2lanes_2104x1560_60fps_regs),
			.regs = mode_2lanes_2104x1560_60fps_regs,
		},
	},
};

static const char * const ov13b10_supply_names[] = {
	"dovdd",        /* Digital I/O power */
	"avdd",         /* Analog power */
	"dvdd",         /* Digital core power */
};

struct ov13b10 {
	struct device *dev;

	struct v4l2_subdev sd;
	struct media_pad pad;

	struct v4l2_ctrl_handler ctrl_handler;

	struct clk *img_clk;
	struct regulator_bulk_data supplies[ARRAY_SIZE(ov13b10_supply_names)];
	struct gpio_desc *reset;

	/* V4L2 Controls */
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;

	/* Supported modes */
	const struct ov13b10_mode *supported_modes;

	/* Current mode */
	const struct ov13b10_mode *cur_mode;

	/* Mutex for serialized access */
	struct mutex mutex;

	u8 supported_modes_num;
	u8 supported_link_freqs_num;

	/* Data lanes used */
	u8 data_lanes;

	/* True if the device has been identified */
	bool identified;
#ifdef OV13B10_UKE
	struct uke_rear_camera_power *uke_power;
	struct v4l2_ctrl *exposure_cluster[2];
	u32 flicker_hz;
#ifdef OV13B10_UKE_FLICKER
	struct uke_camera_flicker_client *flicker;
#endif
	struct i2c_client *uke_eeprom;
	bool uke_calibration_ready;
	bool uke_streaming;
#endif
};

#define to_ov13b10(_sd)	container_of(_sd, struct ov13b10, sd)

/* Read registers up to 4 at a time */
static int ov13b10_read_reg(struct ov13b10 *ov13b,
			    u16 reg, u32 len, u32 *val)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13b->sd);
	struct i2c_msg msgs[2];
	u8 *data_be_p;
	int ret;
	__be32 data_be = 0;
	__be16 reg_addr_be = cpu_to_be16(reg);

	if (len > 4)
		return -EINVAL;

	data_be_p = (u8 *)&data_be;
	/* Write register address */
	msgs[0].addr = client->addr;
	msgs[0].flags = 0;
	msgs[0].len = 2;
	msgs[0].buf = (u8 *)&reg_addr_be;

	/* Read data from register */
	msgs[1].addr = client->addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = &data_be_p[4 - len];

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret != ARRAY_SIZE(msgs))
		return -EIO;

	*val = be32_to_cpu(data_be);

	return 0;
}

/* Write registers up to 4 at a time */
static int ov13b10_write_reg(struct ov13b10 *ov13b,
			     u16 reg, u32 len, u32 __val)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13b->sd);
	int buf_i, val_i;
	u8 buf[6], *val_p;
	__be32 val;

	if (len > 4)
		return -EINVAL;

	buf[0] = reg >> 8;
	buf[1] = reg & 0xff;

	val = cpu_to_be32(__val);
	val_p = (u8 *)&val;
	buf_i = 2;
	val_i = 4 - len;

	while (val_i < 4)
		buf[buf_i++] = val_p[val_i++];

	if (i2c_master_send(client, buf, len + 2) != len + 2)
		return -EIO;

	return 0;
}

/* Write a list of registers */
static int ov13b10_write_regs(struct ov13b10 *ov13b,
			      const struct ov13b10_reg *regs, u32 len)
{
	int ret;
	u32 i;

	for (i = 0; i < len; i++) {
		ret = ov13b10_write_reg(ov13b, regs[i].address, 1,
					regs[i].val);
		if (ret) {
			dev_err_ratelimited(ov13b->dev,
					    "Failed to write reg 0x%4.4x. error = %d\n",
					    regs[i].address, ret);

			return ret;
		}
	}

	return 0;
}

static int ov13b10_write_reg_list(struct ov13b10 *ov13b,
				  const struct ov13b10_reg_list *r_list)
{
	return ov13b10_write_regs(ov13b, r_list->regs, r_list->num_of_regs);
}

/* Open sub-device */
static int ov13b10_open(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	const struct ov13b10_mode *default_mode = ov13b->supported_modes;
	struct v4l2_mbus_framefmt *try_fmt = v4l2_subdev_state_get_format(fh->state,
									  0);

	mutex_lock(&ov13b->mutex);

	/* Initialize try_fmt */
	try_fmt->width = default_mode->width;
	try_fmt->height = default_mode->height;
	try_fmt->code = MEDIA_BUS_FMT_SGRBG10_1X10;
	try_fmt->field = V4L2_FIELD_NONE;

	/* No crop or compose */
	mutex_unlock(&ov13b->mutex);

	return 0;
}

static int ov13b10_update_digital_gain(struct ov13b10 *ov13b, u32 d_gain)
{
	int ret;
	u32 val;

	/*
	 * 0x350C[7:6], 0x350B[7:0], 0x350A[1:0]
	 */

	val = (d_gain & OV13B10_DGTL_GAIN_L_MASK) << OV13B10_DGTL_GAIN_L_SHIFT;
	ret = ov13b10_write_reg(ov13b, OV13B10_REG_DGTL_GAIN_L,
				OV13B10_REG_VALUE_08BIT, val);
	if (ret)
		return ret;

	val = (d_gain >> OV13B10_DGTL_GAIN_M_SHIFT) & OV13B10_DGTL_GAIN_M_MASK;
	ret = ov13b10_write_reg(ov13b, OV13B10_REG_DGTL_GAIN_M,
				OV13B10_REG_VALUE_08BIT, val);
	if (ret)
		return ret;

	val = (d_gain >> OV13B10_DGTL_GAIN_H_SHIFT) & OV13B10_DGTL_GAIN_H_MASK;
	ret = ov13b10_write_reg(ov13b, OV13B10_REG_DGTL_GAIN_H,
				OV13B10_REG_VALUE_08BIT, val);

	return ret;
}

static int ov13b10_enable_test_pattern(struct ov13b10 *ov13b, u32 pattern)
{
	int ret;
	u32 val;

	ret = ov13b10_read_reg(ov13b, OV13B10_REG_TEST_PATTERN,
			       OV13B10_REG_VALUE_08BIT, &val);
	if (ret)
		return ret;

	if (pattern) {
		val &= OV13B10_TEST_PATTERN_MASK;
		val |= ((pattern - 1) << OV13B10_TEST_PATTERN_BAR_SHIFT) |
		     OV13B10_TEST_PATTERN_ENABLE;
	} else {
		val &= ~OV13B10_TEST_PATTERN_ENABLE;
	}

	return ov13b10_write_reg(ov13b, OV13B10_REG_TEST_PATTERN,
				 OV13B10_REG_VALUE_08BIT, val);
}

static int ov13b10_mode_reg(const struct ov13b10_mode *mode, u16 address)
{
	const struct ov13b10_reg_list *list = &mode->reg_list;
	unsigned int i;

	for (i = list->num_of_regs; i > 0; i--)
		if (list->regs[i - 1].address == address)
			return list->regs[i - 1].val;

	return -EINVAL;
}

static int ov13b10_set_flip(struct ov13b10 *ov13b, bool horizontal, bool enabled)
{
	u16 offset_reg = horizontal ? OV13B10_REG_H_WIN_OFFSET : OV13B10_REG_V_WIN_OFFSET;
	u32 mask = horizontal ? BIT(3) : BIT(4) | BIT(5);
	u32 old_format, old_offset, format;
	int mode_format, offset, ret, restore_format, restore_offset;

	mode_format = ov13b10_mode_reg(ov13b->cur_mode, OV13B10_REG_FORMAT1);
	if (mode_format < 0)
		return mode_format;

	/* Always start from the active mode's programmed window offset. */
	offset = ov13b10_mode_reg(ov13b->cur_mode, offset_reg);
	if (offset < 0)
		return offset;
	if (enabled && (!horizontal || !ov13b->cur_mode->hflip_keep_window_offset))
		offset += horizontal ? 1 : -1;
	if (offset < 0 || offset > U8_MAX)
		return -ERANGE;

	ret = ov13b10_read_reg(ov13b, OV13B10_REG_FORMAT1,
			       OV13B10_REG_VALUE_08BIT, &old_format);
	if (ret)
		return ret;
	ret = ov13b10_read_reg(ov13b, offset_reg,
			       OV13B10_REG_VALUE_08BIT, &old_offset);
	if (ret)
		return ret;

	format = old_format & ~mask;
	format |= enabled ? (horizontal ? 0 : mask) : (mode_format & mask);
	if (format == old_format && (u32)offset == old_offset)
		return 0;

	ret = ov13b10_write_reg(ov13b, offset_reg,
				OV13B10_REG_VALUE_08BIT, offset);
	if (!ret)
		ret = ov13b10_write_reg(ov13b, OV13B10_REG_FORMAT1,
					OV13B10_REG_VALUE_08BIT, format);
	if (!ret)
		return 0;

	restore_format = ov13b10_write_reg(ov13b, OV13B10_REG_FORMAT1,
					   OV13B10_REG_VALUE_08BIT, old_format);
	restore_offset = ov13b10_write_reg(ov13b, offset_reg,
					   OV13B10_REG_VALUE_08BIT, old_offset);
	if (restore_format || restore_offset)
		dev_err_ratelimited(ov13b->dev, "Failed to restore sensor flip: %d, %d\n",
				    restore_format, restore_offset);

	return ret;
}

static int ov13b10_set_exposure(struct ov13b10 *ov13b, u32 exposure, u32 optical_hz)
{
#ifdef OV13B10_UKE
	if (optical_hz) {
		const struct ov13b10_mode *mode = ov13b->cur_mode;
		u64 link_freq = link_freq_menu_items[mode->link_freq_index];
		u32 rate = link_freq_to_pixel_rate(link_freq, ov13b->data_lanes);

		exposure = ov_camera_antibanding_lines(exposure, rate, mode->ppl,
						       optical_hz);
	}
#endif
	return ov13b10_write_reg(ov13b, OV13B10_REG_EXPOSURE,
				OV13B10_REG_VALUE_24BIT, exposure);
}

#ifdef OV13B10_UKE_FLICKER
static int ov13b10_flicker_exposure(void *context, u32 hz, bool pending_exposure)
{
	struct ov13b10 *sensor = context;
	struct v4l2_ctrl *exposure = sensor->exposure;
	int ret;

	ret = ov13b10_set_exposure(sensor, pending_exposure ? exposure->val : exposure->cur.val, hz);
	if (!ret)
		sensor->flicker_hz = hz;
	return ret;
}

static int ov13b10_flicker_attach(struct ov13b10 *sensor)
{
	const struct uke_camera_flicker_sensor route = {
		.control_lock = &sensor->mutex,
		.context = sensor,
		.set_frequency = ov13b10_flicker_exposure,
	};
	struct uke_camera_flicker_client *client;
	int ret;

	client = uke_camera_flicker_get(sensor->dev);
	if (IS_ERR_OR_NULL(client))
		return PTR_ERR_OR_ZERO(client);
	ret = client->ops->attach(client->controller, UKE_FLICKER_REAR, &route);
	if (!ret)
		sensor->flicker = client;
	return ret;
}

static void ov13b10_flicker_detach(struct ov13b10 *sensor)
{
	if (!sensor->flicker)
		return;
	mutex_lock(&sensor->mutex);
	sensor->flicker->ops->detach(sensor->flicker->controller, UKE_FLICKER_REAR);
	sensor->flicker = NULL;
	mutex_unlock(&sensor->mutex);
}
#endif

static int ov13b10_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov13b10 *ov13b = container_of(ctrl->handler,
					     struct ov13b10, ctrl_handler);
	u32 optical_hz = 0;
	s64 max;
	int ret;

#ifdef OV13B10_UKE
	if (ctrl->id == V4L2_CID_EXPOSURE && ov13b->exposure_cluster[1]) {
		struct v4l2_ctrl *frequency = ov13b->exposure_cluster[1];

#ifdef OV13B10_UKE_FLICKER
		if (ov13b->flicker && frequency->is_new && frequency->val != frequency->cur.val)
			return ov13b->flicker->ops->set_policy(ov13b->flicker->controller,
							      UKE_FLICKER_REAR, frequency->val);
#endif
		optical_hz = frequency->val == V4L2_CID_POWER_LINE_FREQUENCY_AUTO ?
			ov13b->flicker_hz : ov_camera_antibanding_optical_hz(frequency->val);
	}
#endif
	/* Propagate change of current control to all related controls */
	switch (ctrl->id) {
	case V4L2_CID_VBLANK:
		/* Update max exposure while meeting expected vblanking */
		max = ov13b->cur_mode->height + ctrl->val - 8;
		__v4l2_ctrl_modify_range(ov13b->exposure,
					 ov13b->exposure->minimum,
					 max, ov13b->exposure->step, max);
		break;
	}

	/*
	 * Applying V4L2 control value only happens
	 * when power is up for streaming
	 */
	if (!pm_runtime_get_if_in_use(ov13b->dev))
		return 0;

	ret = 0;
	switch (ctrl->id) {
	case V4L2_CID_ANALOGUE_GAIN:
		ret = ov13b10_write_reg(ov13b, OV13B10_REG_ANALOG_GAIN,
					OV13B10_REG_VALUE_16BIT,
					ctrl->val << 1);
		break;
	case V4L2_CID_DIGITAL_GAIN:
		ret = ov13b10_update_digital_gain(ov13b, ctrl->val);
		break;
	case V4L2_CID_EXPOSURE:
		ret = ov13b10_set_exposure(ov13b, ctrl->val, optical_hz);
		break;
	case V4L2_CID_VBLANK:
		ret = ov13b10_write_reg(ov13b, OV13B10_REG_VTS,
					OV13B10_REG_VALUE_16BIT,
					ov13b->cur_mode->height
					+ ctrl->val);
		break;
	case V4L2_CID_TEST_PATTERN:
		ret = ov13b10_enable_test_pattern(ov13b, ctrl->val);
		break;
	case V4L2_CID_HFLIP:
		ret = ov13b10_set_flip(ov13b, true, ctrl->val);
		break;
	case V4L2_CID_VFLIP:
		ret = ov13b10_set_flip(ov13b, false, ctrl->val);
		break;
	default:
		dev_info(ov13b->dev,
			 "ctrl(id:0x%x,val:0x%x) is not handled\n",
			 ctrl->id, ctrl->val);
		break;
	}

	pm_runtime_put(ov13b->dev);

	return ret;
}

static const struct v4l2_ctrl_ops ov13b10_ctrl_ops = {
	.s_ctrl = ov13b10_set_ctrl,
};

static int ov13b10_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	/* Only one bayer order(GRBG) is supported */
	if (code->index > 0)
		return -EINVAL;

	code->code = MEDIA_BUS_FMT_SGRBG10_1X10;

	return 0;
}

static int ov13b10_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *sd_state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	const struct ov13b10_mode *supported_modes = ov13b->supported_modes;

	if (fse->index >= ov13b->supported_modes_num)
		return -EINVAL;

	if (fse->code != MEDIA_BUS_FMT_SGRBG10_1X10)
		return -EINVAL;

	fse->min_width = supported_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = supported_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static void ov13b10_update_pad_format(const struct ov13b10_mode *mode,
				      struct v4l2_subdev_format *fmt)
{
	fmt->format.width = mode->width;
	fmt->format.height = mode->height;
	fmt->format.code = MEDIA_BUS_FMT_SGRBG10_1X10;
	fmt->format.field = V4L2_FIELD_NONE;
}

static int ov13b10_do_get_pad_format(struct ov13b10 *ov13b,
				     struct v4l2_subdev_state *sd_state,
				     struct v4l2_subdev_format *fmt)
{
	struct v4l2_mbus_framefmt *framefmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		framefmt = v4l2_subdev_state_get_format(sd_state, fmt->pad);
		fmt->format = *framefmt;
	} else {
		ov13b10_update_pad_format(ov13b->cur_mode, fmt);
	}

	return 0;
}

static int ov13b10_get_pad_format(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_format *fmt)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	int ret;

	mutex_lock(&ov13b->mutex);
	ret = ov13b10_do_get_pad_format(ov13b, sd_state, fmt);
	mutex_unlock(&ov13b->mutex);

	return ret;
}

static u32 ov13b10_default_vts(const struct ov13b10 *ov13b,
			       const struct ov13b10_mode *mode)
{
#ifdef OV13B10_UKE
	if (ov13b->uke_power && mode->reg_list.regs == mode_1364x768_120fps_regs)
		return OV13B10_UKE_VTS_720P_30FPS;
#endif
	return mode->vts_def;
}

static int
ov13b10_set_pad_format(struct v4l2_subdev *sd,
		       const struct v4l2_subdev_client_info *ci,
		       struct v4l2_subdev_state *sd_state,
		       struct v4l2_subdev_format *fmt)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	const struct ov13b10_mode *mode;
	const struct ov13b10_mode *supported_modes = ov13b->supported_modes;
	struct v4l2_mbus_framefmt *framefmt;
	s32 vblank_def;
	s32 vblank_min;
	s64 h_blank;
	s64 pixel_rate;
	s64 link_freq;

	mutex_lock(&ov13b->mutex);

	/* Only one raw bayer(GRBG) order is supported */
	if (fmt->format.code != MEDIA_BUS_FMT_SGRBG10_1X10)
		fmt->format.code = MEDIA_BUS_FMT_SGRBG10_1X10;

	mode = v4l2_find_nearest_size(supported_modes,
				      ov13b->supported_modes_num,
				      width, height,
				      fmt->format.width, fmt->format.height);
	ov13b10_update_pad_format(mode, fmt);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		framefmt = v4l2_subdev_state_get_format(sd_state, fmt->pad);
		*framefmt = fmt->format;
	} else {
		ov13b->cur_mode = mode;
		__v4l2_ctrl_s_ctrl(ov13b->link_freq, mode->link_freq_index);
		link_freq = link_freq_menu_items[mode->link_freq_index];
		pixel_rate = link_freq_to_pixel_rate(link_freq,
						     ov13b->data_lanes);
		__v4l2_ctrl_s_ctrl_int64(ov13b->pixel_rate, pixel_rate);

		/* Update limits and set FPS to default */
		vblank_def = ov13b10_default_vts(ov13b, mode) - mode->height;
		vblank_min = mode->vts_min - mode->height;
		__v4l2_ctrl_modify_range(ov13b->vblank, vblank_min,
					 OV13B10_VTS_MAX - mode->height,
					 1, vblank_def);
		__v4l2_ctrl_s_ctrl(ov13b->vblank, vblank_def);
		h_blank = mode->ppl - mode->width;
		__v4l2_ctrl_modify_range(ov13b->hblank, h_blank,
					 h_blank, 1, h_blank);
	}

	mutex_unlock(&ov13b->mutex);

	return 0;
}

/* Verify chip ID */
static int ov13b10_identify_module(struct ov13b10 *ov13b)
{
	int ret;
	u32 val;

	if (ov13b->identified)
		return 0;

	ret = ov13b10_read_reg(ov13b, OV13B10_REG_CHIP_ID,
			       OV13B10_REG_VALUE_24BIT, &val);
	if (ret)
		return ret;

	if (val != OV13B10_CHIP_ID) {
		dev_err(ov13b->dev, "chip id mismatch: %x!=%x\n",
			OV13B10_CHIP_ID, val);
		return -EIO;
	}

	ov13b->identified = true;

	return 0;
}

#ifdef OV13B10_UKE
static int ov13b10_uke_check_ids(const struct uke_rear_camera_sample *sample)
{
	if (sample->oem_result)
		return sample->oem_result;
	if (sample->model_result)
		return sample->model_result;
	return sample->oem_id == 0x0d42 && sample->model_id == OV13B10_CHIP_ID ? 0 : -ENODEV;
}
#endif

static int ov13b10_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov13b10 *ov13b10 = to_ov13b10(sd);

#ifdef OV13B10_UKE
	if (ov13b10->uke_power)
		return uke_rear_camera_power_off(ov13b10->uke_power);
#endif

	gpiod_set_value_cansleep(ov13b10->reset, 1);
	regulator_bulk_disable(ARRAY_SIZE(ov13b10_supply_names),
			       ov13b10->supplies);

	clk_disable_unprepare(ov13b10->img_clk);

	return 0;
}

static int ov13b10_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov13b10 *ov13b10 = to_ov13b10(sd);
	int ret;

#ifdef OV13B10_UKE
	if (ov13b10->uke_power) {
		struct uke_rear_camera_sample sample = {};
		int cleanup;

		ret = uke_rear_camera_power_on(ov13b10->uke_power);
		if (ret)
			return ret;
		uke_rear_camera_read_ids(to_i2c_client(dev), &sample);
		ret = ov13b10_uke_check_ids(&sample);
		if (ret) {
			cleanup = uke_rear_camera_power_off(ov13b10->uke_power);
			return cleanup ?: ret;
		}
		ov13b10->identified = true;
		return 0;
	}
#endif

	ret = clk_prepare_enable(ov13b10->img_clk);
	if (ret < 0) {
		dev_err(dev, "failed to enable imaging clock: %d", ret);
		return ret;
	}
	ret = regulator_bulk_enable(ARRAY_SIZE(ov13b10_supply_names),
				    ov13b10->supplies);
	if (ret < 0) {
		dev_err(dev, "failed to enable regulators\n");
		clk_disable_unprepare(ov13b10->img_clk);
		return ret;
	}

	gpiod_set_value_cansleep(ov13b10->reset, 0);
	/* 5ms to wait ready after XSHUTDN assert */
	usleep_range(5000, 5500);

	return 0;
}

static int ov13b10_start_streaming(struct ov13b10 *ov13b)
{
	const struct ov13b10_reg_list *reg_list;
	int ret, link_freq_index;

	ret = ov13b10_identify_module(ov13b);
	if (ret)
		return ret;

	/* Get out of from software reset */
	ret = ov13b10_write_reg(ov13b, OV13B10_REG_SOFTWARE_RST,
				OV13B10_REG_VALUE_08BIT, OV13B10_SOFTWARE_RST);
	if (ret) {
		dev_err(ov13b->dev, "%s failed to set powerup registers\n",
			__func__);
		return ret;
	}

	link_freq_index = ov13b->cur_mode->link_freq_index;
	reg_list = &link_freq_configs[link_freq_index].reg_list;
	ret = ov13b10_write_reg_list(ov13b, reg_list);
	if (ret) {
		dev_err(ov13b->dev, "%s failed to set plls\n", __func__);
		return ret;
	}

	/* Apply default values of current mode */
	reg_list = &ov13b->cur_mode->reg_list;
	ret = ov13b10_write_reg_list(ov13b, reg_list);
	if (!ret && ov13b->cur_mode->crop_regs.num_of_regs)
		ret = ov13b10_write_reg_list(ov13b, &ov13b->cur_mode->crop_regs);
	if (ret) {
		dev_err(ov13b->dev, "%s failed to set mode\n", __func__);
		return ret;
	}

	/* Apply customized values from user */
	ret =  __v4l2_ctrl_handler_setup(ov13b->sd.ctrl_handler);
	if (ret)
		return ret;

	return ov13b10_write_reg(ov13b, OV13B10_REG_MODE_SELECT,
				 OV13B10_REG_VALUE_08BIT,
				 OV13B10_MODE_STREAMING);
}

/* Stop streaming */
static int ov13b10_stop_streaming(struct ov13b10 *ov13b)
{
	return ov13b10_write_reg(ov13b, OV13B10_REG_MODE_SELECT,
				 OV13B10_REG_VALUE_08BIT, OV13B10_MODE_STANDBY);
}

static int ov13b10_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	int ret = 0;

	mutex_lock(&ov13b->mutex);

#ifdef OV13B10_UKE
	if (ov13b->uke_power && ov13b->uke_streaming == !!enable)
		goto err_unlock;
#endif
	if (enable) {
		ret = pm_runtime_resume_and_get(ov13b->dev);
		if (ret < 0)
			goto err_unlock;

		/*
		 * Apply default & customized values
		 * and then start streaming.
		 */
		ret = ov13b10_start_streaming(ov13b);
#ifdef OV13B10_UKE_FLICKER
		if (!ret && ov13b->flicker) {
			ret = ov13b->flicker->ops->set_stream(ov13b->flicker->controller,
							    UKE_FLICKER_REAR, true);
			if (ret)
				ov13b10_stop_streaming(ov13b);
		}
#endif
		if (ret)
			goto err_rpm_put;
	} else {
#ifdef OV13B10_UKE_FLICKER
		if (ov13b->flicker) {
			ov13b->flicker->ops->set_stream(ov13b->flicker->controller,
						      UKE_FLICKER_REAR, false);
			ov13b->flicker_hz = 0;
		}
#endif
#ifdef OV13B10_UKE
		if (ov13b->uke_power) {
			int cleanup;

			ret = ov13b10_stop_streaming(ov13b);
			cleanup = pm_runtime_put_sync_suspend(ov13b->dev);
			if (cleanup < 0)
				ret = cleanup;
			goto stream_done;
		}
#endif
		ov13b10_stop_streaming(ov13b);
		pm_runtime_put(ov13b->dev);
	}

#ifdef OV13B10_UKE
stream_done:
	if (ov13b->uke_power)
		ov13b->uke_streaming = !!enable;
#endif
	mutex_unlock(&ov13b->mutex);

	return ret;

err_rpm_put:
#ifdef OV13B10_UKE
	if (ov13b->uke_power) {
		int cleanup = pm_runtime_put_sync_suspend(ov13b->dev);

		if (cleanup < 0)
			ret = cleanup;
		goto err_unlock;
	}
#endif
	pm_runtime_put(ov13b->dev);
err_unlock:
	mutex_unlock(&ov13b->mutex);

	return ret;
}

static int ov13b10_suspend(struct device *dev)
{
	return ov13b10_power_off(dev);
}

static int ov13b10_resume(struct device *dev)
{
	return ov13b10_power_on(dev);
}

static const struct v4l2_subdev_video_ops ov13b10_video_ops = {
	.s_stream = ov13b10_set_stream,
};

/* Visible area of each mode, from its window and offset registers. */
static const struct {
	u32 width, height;
	struct v4l2_rect crop;
} ov13b10_crops[] = {
	{ 4208, 3120, { 15, 17, 4208, 3120 } },
	{ 4208, 2352, { 15, 401, 4208, 2352 } },
	{ 4160, 3120, { 39, 17, 4160, 3120 } },
	{ 4160, 2340, { 39, 407, 4160, 2340 } },
	{ 2104, 1560, { 14, 18, 4208, 3120 } },
	{ 2104, 1184, { 14, 390, 4208, 2368 } },
	{ 2080, 1170, { 38, 410, 4160, 2340 } },
	{ 1364, 768, { 754, 854, 2728, 1536 } },
};

static int ov13b10_get_selection(struct v4l2_subdev *sd,
				 const struct v4l2_subdev_client_info *ci,
				 struct v4l2_subdev_state *sd_state,
				 struct v4l2_subdev_selection *sel)
{
	struct ov13b10 *ov13b = to_ov13b10(sd);
	u32 width, height;
	unsigned int i;

	if (sel->pad)
		return -EINVAL;

	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
		mutex_lock(&ov13b->mutex);
		if (sel->which == V4L2_SUBDEV_FORMAT_TRY) {
			const struct v4l2_mbus_framefmt *fmt =
				v4l2_subdev_state_get_format(sd_state, sel->pad);

			width = fmt->width;
			height = fmt->height;
		} else {
			width = ov13b->cur_mode->width;
			height = ov13b->cur_mode->height;
		}
		mutex_unlock(&ov13b->mutex);
		for (i = 0; i < ARRAY_SIZE(ov13b10_crops); i++) {
			if (ov13b10_crops[i].width == width &&
			    ov13b10_crops[i].height == height) {
				sel->r = ov13b10_crops[i].crop;
				return 0;
			}
		}
		return -EINVAL;
	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r = (struct v4l2_rect){ 0, 0, 4240, 3152 };
		return 0;
	case V4L2_SEL_TGT_CROP_BOUNDS:
	case V4L2_SEL_TGT_CROP_DEFAULT:
		sel->r = (struct v4l2_rect){ 0, 8, 4240, 3136 };
		return 0;
	}
	return -EINVAL;
}

static int ov13b10_enum_frame_interval(struct v4l2_subdev *sd,
				      struct v4l2_subdev_state *state,
				      struct v4l2_subdev_frame_interval_enum *fie)
{
	struct ov13b10 *sensor = to_ov13b10(sd);
	unsigned int i;

	if (fie->pad || fie->stream || fie->index ||
	    fie->code != MEDIA_BUS_FMT_SGRBG10_1X10)
		return -EINVAL;

	for (i = 0; i < sensor->supported_modes_num; i++) {
		const struct ov13b10_mode *mode = &sensor->supported_modes[i];
		u32 rate;

		if (mode->width != fie->width || mode->height != fie->height)
			continue;

		rate = link_freq_to_pixel_rate(link_freq_menu_items[mode->link_freq_index],
					       sensor->data_lanes);
		ov_camera_interval(&fie->interval, rate, mode->ppl,
				   ov13b10_default_vts(sensor, mode));
		return 0;
	}

	return -EINVAL;
}

static int ov13b10_get_frame_interval(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state,
				     struct v4l2_subdev_frame_interval *fi)
{
	struct ov13b10 *sensor = to_ov13b10(sd);
	int ret;

	mutex_lock(&sensor->mutex);
	ret = ov_camera_active_interval(fi, sensor->cur_mode->width,
					sensor->cur_mode->height, sensor->pixel_rate,
					sensor->hblank, sensor->vblank, false);
	mutex_unlock(&sensor->mutex);

	return ret;
}

static int ov13b10_set_frame_interval(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state,
				     struct v4l2_subdev_frame_interval *fi)
{
	struct ov13b10 *sensor = to_ov13b10(sd);
	int ret;

	mutex_lock(&sensor->mutex);
	ret = ov_camera_active_interval(fi, sensor->cur_mode->width,
					sensor->cur_mode->height, sensor->pixel_rate,
					sensor->hblank, sensor->vblank, true);
	mutex_unlock(&sensor->mutex);

	return ret;
}

static const struct v4l2_subdev_pad_ops ov13b10_pad_ops = {
	.enum_mbus_code = ov13b10_enum_mbus_code,
	.get_selection = ov13b10_get_selection,
	.get_fmt = ov13b10_get_pad_format,
	.set_fmt = ov13b10_set_pad_format,
	.enum_frame_size = ov13b10_enum_frame_size,
	.enum_frame_interval = ov13b10_enum_frame_interval,
	.get_frame_interval = ov13b10_get_frame_interval,
	.set_frame_interval = ov13b10_set_frame_interval,
};

#ifdef OV13B10_UKE
static const struct v4l2_subdev_core_ops ov13b10_core_ops = {
	.subscribe_event = v4l2_ctrl_subdev_subscribe_event,
	.unsubscribe_event = v4l2_event_subdev_unsubscribe,
};
#endif

static const struct v4l2_subdev_ops ov13b10_subdev_ops = {
#ifdef OV13B10_UKE
	.core = &ov13b10_core_ops,
#endif
	.video = &ov13b10_video_ops,
	.pad = &ov13b10_pad_ops,
};

static const struct media_entity_operations ov13b10_subdev_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static const struct v4l2_subdev_internal_ops ov13b10_internal_ops = {
	.open = ov13b10_open,
};

/* Initialize control handlers */
static int ov13b10_init_controls(struct ov13b10 *ov13b)
{
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl_handler *ctrl_hdlr;
	s64 digital_gain_default = OV13B10_DGTL_GAIN_DEFAULT;
	s64 exposure_max;
	s64 vblank_def;
	s64 vblank_min;
	s64 hblank;
	s64 pixel_rate_min;
	s64 pixel_rate_max;
	const struct ov13b10_mode *mode;
	u32 max;
	int ret;

	ctrl_hdlr = &ov13b->ctrl_handler;
	ret = v4l2_ctrl_handler_init(ctrl_hdlr, 10);
	if (ret)
		return ret;

	mutex_init(&ov13b->mutex);
#ifdef OV13B10_UKE_FLICKER
	if (ov13b->uke_power) {
		ret = ov13b10_flicker_attach(ov13b);
		if (ret)
			goto error;
	}
#endif
	ctrl_hdlr->lock = &ov13b->mutex;
	max = ov13b->supported_link_freqs_num - 1;
	ov13b->link_freq = v4l2_ctrl_new_int_menu(ctrl_hdlr, NULL,
						  V4L2_CID_LINK_FREQ,
						  max,
						  0,
						  link_freq_menu_items);
	if (ov13b->link_freq)
		ov13b->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	pixel_rate_max = link_freq_to_pixel_rate(link_freq_menu_items[0],
						 ov13b->data_lanes);
	pixel_rate_min = 0;
	/* By default, PIXEL_RATE is read only */
	ov13b->pixel_rate = v4l2_ctrl_new_std(ctrl_hdlr, NULL,
					      V4L2_CID_PIXEL_RATE,
					      pixel_rate_min, pixel_rate_max,
					      1, pixel_rate_max);

	mode = ov13b->cur_mode;
	vblank_def = ov13b10_default_vts(ov13b, mode) - mode->height;
	vblank_min = mode->vts_min - mode->height;
	ov13b->vblank = v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops,
					  V4L2_CID_VBLANK,
					  vblank_min,
					  OV13B10_VTS_MAX - mode->height, 1,
					  vblank_def);

	hblank = mode->ppl - mode->width;
	ov13b->hblank = v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops,
					  V4L2_CID_HBLANK,
					  hblank, hblank, 1, hblank);
	if (ov13b->hblank)
		ov13b->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	exposure_max = mode->height + vblank_def - 8;
	ov13b->exposure = v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops,
					    V4L2_CID_EXPOSURE,
					    OV13B10_EXPOSURE_MIN,
					    exposure_max, OV13B10_EXPOSURE_STEP,
					    exposure_max);

#ifdef OV13B10_UKE
	if (ov13b->uke_power) {
		struct v4l2_ctrl *frequency;
		int maximum = V4L2_CID_POWER_LINE_FREQUENCY_60HZ;

#ifdef OV13B10_UKE_FLICKER
		if (ov13b->flicker)
			maximum = V4L2_CID_POWER_LINE_FREQUENCY_AUTO;
#endif
		frequency = v4l2_ctrl_new_std_menu(ctrl_hdlr, &ov13b10_ctrl_ops,
						   V4L2_CID_POWER_LINE_FREQUENCY,
						   maximum, 0,
						   V4L2_CID_POWER_LINE_FREQUENCY_DISABLED);
		if (ctrl_hdlr->error) {
			ret = ctrl_hdlr->error;
			goto error;
		}

		ov13b->exposure_cluster[0] = ov13b->exposure;
		ov13b->exposure_cluster[1] = frequency;
		v4l2_ctrl_cluster(ARRAY_SIZE(ov13b->exposure_cluster),
				  ov13b->exposure_cluster);
	}
#endif

	v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  OV13B10_ANA_GAIN_MIN, OV13B10_ANA_GAIN_MAX,
			  OV13B10_ANA_GAIN_STEP, OV13B10_ANA_GAIN_DEFAULT);

	/* Digital gain */
#ifdef OV13B10_UKE
	/* The fitted exposure algorithm starts with unity sensor digital gain. */
	if (ov13b->uke_power)
		digital_gain_default = OV13B10_DGTL_GAIN_MIN;
#endif
	v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  OV13B10_DGTL_GAIN_MIN, OV13B10_DGTL_GAIN_MAX,
			  OV13B10_DGTL_GAIN_STEP, digital_gain_default);

	v4l2_ctrl_new_std_menu_items(ctrl_hdlr, &ov13b10_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(ov13b10_test_pattern_menu) - 1,
				     0, 0, ov13b10_test_pattern_menu);

	v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops,
			  V4L2_CID_HFLIP, 0, 1, 1, 0);
	v4l2_ctrl_new_std(ctrl_hdlr, &ov13b10_ctrl_ops,
			  V4L2_CID_VFLIP, 0, 1, 1, 0);

	if (ctrl_hdlr->error) {
		ret = ctrl_hdlr->error;
		dev_err(ov13b->dev, "%s control init failed (%d)\n",
			__func__, ret);
		goto error;
	}

	ret = v4l2_fwnode_device_parse(ov13b->dev, &props);
	if (ret)
		goto error;

	ret = v4l2_ctrl_new_fwnode_properties(ctrl_hdlr, &ov13b10_ctrl_ops,
					      &props);
	if (ret)
		goto error;

	ov13b->sd.ctrl_handler = ctrl_hdlr;

	return 0;

error:
#ifdef OV13B10_UKE_FLICKER
	ov13b10_flicker_detach(ov13b);
#endif
	v4l2_ctrl_handler_free(ctrl_hdlr);
	mutex_destroy(&ov13b->mutex);

	return ret;
}

static void ov13b10_free_controls(struct ov13b10 *ov13b)
{
#ifdef OV13B10_UKE_FLICKER
	ov13b10_flicker_detach(ov13b);
#endif
	v4l2_ctrl_handler_free(ov13b->sd.ctrl_handler);
	mutex_destroy(&ov13b->mutex);
}

static int ov13b10_get_pm_resources(struct ov13b10 *ov13b)
{
	unsigned long freq;
	int ret;

	ov13b->reset = devm_gpiod_get_optional(ov13b->dev, "reset",
					       GPIOD_OUT_LOW);
	if (IS_ERR(ov13b->reset))
		return dev_err_probe(ov13b->dev, PTR_ERR(ov13b->reset),
				     "failed to get reset gpio\n");

	ov13b->img_clk = devm_v4l2_sensor_clk_get(ov13b->dev, NULL);
	if (IS_ERR(ov13b->img_clk))
		return dev_err_probe(ov13b->dev, PTR_ERR(ov13b->img_clk),
				     "failed to get imaging clock\n");

	freq = clk_get_rate(ov13b->img_clk);
	if (freq != OV13B10_EXT_CLK)
		return dev_err_probe(ov13b->dev, -EINVAL,
				     "external clock %lu is not supported\n",
				     freq);

	for (unsigned int i = 0; i < ARRAY_SIZE(ov13b10_supply_names); i++)
		ov13b->supplies[i].supply = ov13b10_supply_names[i];

	ret = devm_regulator_bulk_get(ov13b->dev,
				      ARRAY_SIZE(ov13b10_supply_names),
				      ov13b->supplies);
	if (ret)
		return dev_err_probe(ov13b->dev, ret,
				     "failed to get regulators\n");
	return 0;
}

static int ov13b10_check_hwcfg(struct ov13b10 *ov13b)
{
	struct v4l2_fwnode_endpoint bus_cfg = {
		.bus_type = V4L2_MBUS_CSI2_DPHY
	};
	struct device *dev = ov13b->dev;
	struct fwnode_handle *ep;
	struct fwnode_handle *fwnode = dev_fwnode(dev);
	unsigned int i, j;
	int ret;
	u8 dlane;

	if (!fwnode)
		return -ENXIO;

	ep = fwnode_graph_get_next_endpoint(fwnode, NULL);
	if (!ep)
		return -EPROBE_DEFER;

	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &bus_cfg);
	fwnode_handle_put(ep);
	if (ret)
		return ret;

	dlane = bus_cfg.bus.mipi_csi2.num_data_lanes;
	ov13b->supported_link_freqs_num = 1;
#ifdef OV13B10_UKE
	if (ov13b->uke_power) {
		if (dlane != OV13B10_4_DATA_LANES ||
		    !bus_cfg.nr_of_link_frequencies ||
		    bus_cfg.nr_of_link_frequencies > ARRAY_SIZE(link_freq_menu_items)) {
			ret = -EINVAL;
			goto out_err;
		}
		ov13b->supported_link_freqs_num = bus_cfg.nr_of_link_frequencies;
		for (i = 0; i < dlane; i++) {
			if (bus_cfg.bus.mipi_csi2.data_lanes[i] != i) {
				ret = -EINVAL;
				goto out_err;
			}
		}
	}
#endif
	switch (dlane) {
	case OV13B10_4_DATA_LANES:
		ov13b->supported_modes = supported_4_lanes_modes;
		ov13b->supported_modes_num =
			ARRAY_SIZE(supported_4_lanes_modes) - 2;
#ifdef OV13B10_UKE
		/* The second firmware frequency admits the second fitted mode. */
		if (ov13b->uke_power)
			ov13b->supported_modes_num += ov13b->supported_link_freqs_num;
#endif
		break;

	case OV13B10_2_DATA_LANES:
		ov13b->supported_modes = supported_2_lanes_modes;
		ov13b->supported_modes_num =
			ARRAY_SIZE(supported_2_lanes_modes);
		break;

	default:
		dev_err(dev, "number of CSI2 data lanes %d is not supported",
			dlane);
		ret = -EINVAL;
		goto out_err;
	}

	ov13b->data_lanes = dlane;
	ov13b->cur_mode = ov13b->supported_modes;
	dev_dbg(dev, "%u lanes with %u modes selected\n",
		ov13b->data_lanes, ov13b->supported_modes_num);

	if (!bus_cfg.nr_of_link_frequencies) {
		dev_err(dev, "no link frequencies defined");
		ret = -EINVAL;
		goto out_err;
	}

	for (i = 0; i < ov13b->supported_link_freqs_num; i++) {
		for (j = 0; j < bus_cfg.nr_of_link_frequencies; j++) {
			if (link_freq_menu_items[i] ==
				bus_cfg.link_frequencies[j])
				break;
		}

		if (j == bus_cfg.nr_of_link_frequencies) {
			dev_err(dev, "no link frequency %lld supported",
				link_freq_menu_items[i]);
			ret = -EINVAL;
			goto out_err;
		}
	}

out_err:
	v4l2_fwnode_endpoint_free(&bus_cfg);

	return ret;
}

#ifdef OV13B10_UKE
#define UKE_REAR_EEPROM_ADDR		0x51
#define UKE_REAR_CALIBRATION_SIZE	8100
#define UKE_REAR_CALIBRATION_CHUNK	12

static int ov13b10_uke_calibration_read(void *priv, unsigned int offset,
				       void *value, size_t count)
{
	struct ov13b10 *ov13b = priv;
	struct device *dev = ov13b->dev;
	struct i2c_client *eeprom = ov13b->uke_eeprom;
	u8 *buf = value;
	size_t done = 0;
	int ret, cleanup;

	if (offset > UKE_REAR_CALIBRATION_SIZE ||
	    count > UKE_REAR_CALIBRATION_SIZE - offset)
		return -EINVAL;
	if (!count)
		return 0;

	mutex_lock(&ov13b->mutex);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		goto out_unlock;

	while (done < count) {
		u16 address = offset + done;
		u8 pointer[] = { address >> 8, address };
		u16 len = min_t(size_t, count - done, UKE_REAR_CALIBRATION_CHUNK);
		struct i2c_msg msgs[] = {
			{ .addr = eeprom->addr, .len = sizeof(pointer), .buf = pointer },
			{ .addr = eeprom->addr, .len = len, .buf = buf + done,
			  .flags = I2C_M_RD },
		};

		ret = i2c_transfer(eeprom->adapter, msgs, ARRAY_SIZE(msgs));
		if (ret != ARRAY_SIZE(msgs)) {
			if (ret >= 0)
				ret = -EIO;
			break;
		}
		done += len;
	}

	cleanup = pm_runtime_put_sync_suspend(dev);
	if (cleanup < 0)
		ret = cleanup;

out_unlock:
	mutex_unlock(&ov13b->mutex);
	return ret < 0 ? ret : 0;
}

static ssize_t ov13b10_uke_read_calibration(struct file *file, struct kobject *kobj,
					   const struct bin_attribute *attr,
					   char *buf, loff_t pos, size_t count)
{
	struct device *dev = kobj_to_dev(kobj);
	struct ov13b10 *ov13b = to_ov13b10(dev_get_drvdata(dev));
	int ret;

	if (pos < 0 || pos > UKE_REAR_CALIBRATION_SIZE)
		return -EINVAL;

	ret = ov13b10_uke_calibration_read(ov13b, pos, buf, count);
	return ret < 0 ? ret : (ssize_t)count;
}

static const struct bin_attribute ov13b10_uke_calibration = {
	.attr = { .name = "calibration", .mode = 0400 },
	.size = UKE_REAR_CALIBRATION_SIZE,
	.read = ov13b10_uke_read_calibration,
};

static int ov13b10_uke_add_calibration(struct i2c_client *client, struct ov13b10 *ov13b)
{
	struct nvmem_config config = {
		.dev = &client->dev,
		.name = "uke-rear-calibration",
		.id = NVMEM_DEVID_AUTO,
		.type = NVMEM_TYPE_EEPROM,
		.owner = THIS_MODULE,
		.size = UKE_REAR_CALIBRATION_SIZE,
		.word_size = 1,
		.stride = 1,
		.read_only = true,
		.root_only = true,
		.reg_read = ov13b10_uke_calibration_read,
		.priv = ov13b,
	};
	struct nvmem_device *nvmem;
	int ret;

	if (!i2c_check_quirks(client->adapter, I2C_AQ_COMB_WRITE_THEN_READ))
		return -EOPNOTSUPP;

	ov13b->uke_eeprom = devm_i2c_new_dummy_device(&client->dev, client->adapter,
						    UKE_REAR_EEPROM_ADDR);
	if (IS_ERR(ov13b->uke_eeprom))
		return PTR_ERR(ov13b->uke_eeprom);

	ret = device_create_bin_file(&client->dev, &ov13b10_uke_calibration);
	if (ret)
		return ret;
	ov13b->uke_calibration_ready = true;

	if (IS_ENABLED(CONFIG_NVMEM)) {
		nvmem = devm_nvmem_register(&client->dev, &config);
		if (IS_ERR(nvmem))
			dev_warn(&client->dev, "rear calibration NVMEM unavailable: %ld\n",
				 PTR_ERR(nvmem));
	}
	return 0;
}

static void ov13b10_uke_remove_calibration(struct ov13b10 *ov13b)
{
	if (ov13b->uke_calibration_ready) {
		device_remove_bin_file(ov13b->dev, &ov13b10_uke_calibration);
		ov13b->uke_calibration_ready = false;
	}
}
#endif

static int ov13b10_probe(struct i2c_client *client)
{
	struct ov13b10 *ov13b;
	bool full_power;
	int ret;

	ov13b = devm_kzalloc_obj(&client->dev, *ov13b);
	if (!ov13b)
		return -ENOMEM;

	ov13b->dev = &client->dev;

#ifdef OV13B10_UKE
	if (of_device_is_compatible(ov13b->dev->of_node, "xiaomi,uke-ov13b10")) {
		if (!uke_rear_camera_check_bus(client))
			return -ENODEV;
		ret = uke_rear_camera_check_pins(ov13b->dev->of_node);
		if (ret)
			return ret;
		ov13b->uke_power = devm_kzalloc(ov13b->dev, sizeof(*ov13b->uke_power),
					      GFP_KERNEL);
		if (!ov13b->uke_power)
			return -ENOMEM;
	}
#endif

	/* Check HW config */
	ret = ov13b10_check_hwcfg(ov13b);
	if (ret) {
		dev_err(ov13b->dev, "failed to check hwcfg: %d", ret);
		return ret;
	}

	/* Initialize subdev */
	v4l2_i2c_subdev_init(&ov13b->sd, client, &ov13b10_subdev_ops);

	full_power = false;
#ifdef OV13B10_UKE
	if (ov13b->uke_power) {
		struct uke_rear_camera_sample sample = {};

		ret = uke_rear_camera_get_resources(ov13b->dev, ov13b->uke_power);
		if (ret)
			return dev_err_probe(ov13b->dev, ret, "rear camera resources\n");
		ret = uke_rear_camera_sample(client, ov13b->uke_power, &sample);
		if (ov13b->uke_power->fault) {
			/* Keep ownership on failed park; publish no media entity. */
			dev_err(ov13b->dev, "rear camera power fault %d\n", ov13b->uke_power->fault);
			return 0;
		}
		if (!ret)
			ret = ov13b10_uke_check_ids(&sample);
		if (ret)
			return dev_err_probe(ov13b->dev, ret, "fitted rear camera identity\n");
		/* Match the sensor model used by camera userspace. */
		v4l2_i2c_subdev_set_name(&ov13b->sd, client, "ov13b10", NULL);
	} else
#endif
	{
		ret = ov13b10_get_pm_resources(ov13b);
		if (ret)
			return ret;

		full_power = acpi_dev_state_d0(ov13b->dev);
	}
	if (full_power) {
		ret = ov13b10_power_on(ov13b->dev);
		if (ret) {
			dev_err(ov13b->dev, "failed to power on\n");
			return ret;
		}

		/* Check module identity */
		ret = ov13b10_identify_module(ov13b);
		if (ret) {
			dev_err(ov13b->dev, "failed to find sensor: %d\n", ret);
			goto error_power_off;
		}
	}

	ret = ov13b10_init_controls(ov13b);
	if (ret)
		goto error_power_off;

	/* Initialize subdev */
	ov13b->sd.internal_ops = &ov13b10_internal_ops;
	ov13b->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
#ifdef OV13B10_UKE
	ov13b->sd.flags |= V4L2_SUBDEV_FL_HAS_EVENTS;
#endif
	ov13b->sd.entity.ops = &ov13b10_subdev_entity_ops;
	ov13b->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;

	/* Initialize source pad */
	ov13b->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&ov13b->sd.entity, 1, &ov13b->pad);
	if (ret) {
		dev_err(ov13b->dev, "%s failed:%d\n", __func__, ret);
		goto error_handler_free;
	}


	/*
	 * Device is already turned on by i2c-core with ACPI domain PM.
	 * Enable runtime PM and turn off the device.
	 */
	/* Set the device's state to active if it's in D0 state. */
	if (full_power)
		pm_runtime_set_active(ov13b->dev);
	pm_runtime_enable(ov13b->dev);
	pm_runtime_idle(ov13b->dev);

	ret = v4l2_async_register_subdev_sensor(&ov13b->sd);
	if (ret < 0)
		goto error_media_entity_runtime_pm;

#ifdef OV13B10_UKE
	if (ov13b->uke_power) {
		ret = ov13b10_uke_add_calibration(client, ov13b);
		if (ret)
			dev_warn(ov13b->dev, "rear calibration unavailable: %d\n", ret);
	}
#endif
	return 0;

error_media_entity_runtime_pm:
	pm_runtime_disable(ov13b->dev);
	if (full_power)
		pm_runtime_set_suspended(ov13b->dev);
	media_entity_cleanup(&ov13b->sd.entity);

error_handler_free:
	ov13b10_free_controls(ov13b);
	dev_err(ov13b->dev, "%s failed:%d\n", __func__, ret);

error_power_off:
#ifdef OV13B10_UKE
	if (ov13b->uke_power)
		return ret;
#endif
	ov13b10_power_off(ov13b->dev);

	return ret;
}

static void ov13b10_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov13b10 *ov13b = to_ov13b10(sd);

#ifdef OV13B10_UKE
	if (ov13b->uke_power && !sd->ctrl_handler)
		return;
	ov13b10_uke_remove_calibration(ov13b);
#endif
	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	ov13b10_free_controls(ov13b);

	pm_runtime_disable(ov13b->dev);
	pm_runtime_set_suspended(ov13b->dev);
}

static DEFINE_RUNTIME_DEV_PM_OPS(ov13b10_pm_ops, ov13b10_suspend,
				 ov13b10_resume, NULL);

#ifdef CONFIG_ACPI
static const struct acpi_device_id ov13b10_acpi_ids[] = {
	{"OVTIDB10"},
	{"OVTI13B1"},
	{"OMNI13B1"},   /* ASUS ROG Flow Z13 (GZ302) uses this ACPI ID */
	{ /* sentinel */ }
};

MODULE_DEVICE_TABLE(acpi, ov13b10_acpi_ids);
#endif

static const struct of_device_id ov13b10_of_match[] = {
	{ .compatible = "ovti,ov13b10" },
	{ }
};
MODULE_DEVICE_TABLE(of, ov13b10_of_match);

static struct i2c_driver ov13b10_i2c_driver = {
	.driver = {
		.name = "ov13b10",
		.pm = pm_ptr(&ov13b10_pm_ops),
		.acpi_match_table = ACPI_PTR(ov13b10_acpi_ids),
		.of_match_table = ov13b10_of_match,
	},
	.probe = ov13b10_probe,
	.remove = ov13b10_remove,
	.flags = I2C_DRV_ACPI_WAIVE_D0_PROBE,
};

module_i2c_driver(ov13b10_i2c_driver);

#ifdef OV13B10_UKE
static int __maybe_unused ov13b10_uke_system_suspend(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov13b10 *ov13b = to_ov13b10(sd);
	int ret;

	if (!sd->ctrl_handler)
		return READ_ONCE(ov13b->uke_power->fault);

	mutex_lock(&ov13b->mutex);
	ret = ov13b->uke_power->fault;
	if (!ret)
		ret = ov13b->uke_streaming ? -EBUSY : pm_runtime_force_suspend(dev);
	mutex_unlock(&ov13b->mutex);
	return ret;
}

static void ov13b10_uke_shutdown(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	int ret;

	if (!sd->ctrl_handler)
		return;
	ov13b10_uke_remove_calibration(to_ov13b10(sd));
	ret = ov13b10_set_stream(sd, 0);
	if (ret)
		dev_err(&client->dev, "rear camera shutdown: %d\n", ret);
}

static const struct dev_pm_ops ov13b10_uke_pm_ops = {
	SET_RUNTIME_PM_OPS(ov13b10_suspend, ov13b10_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(ov13b10_uke_system_suspend, pm_runtime_force_resume)
};

static const struct of_device_id ov13b10_uke_of_match[] = {
	{ .compatible = "xiaomi,uke-ov13b10" },
	{ }
};

static struct i2c_driver ov13b10_uke_driver = {
	.driver = {
		.name = "uke-ov13b10",
		.of_match_table = ov13b10_uke_of_match,
		.pm = pm_ptr(&ov13b10_uke_pm_ops),
		.suppress_bind_attrs = true,
	},
	.probe = ov13b10_probe,
	.remove = ov13b10_remove,
	.shutdown = ov13b10_uke_shutdown,
};
builtin_i2c_driver(ov13b10_uke_driver);
#endif

MODULE_AUTHOR("Kao, Arec <arec.kao@intel.com>");
MODULE_DESCRIPTION("Omnivision ov13b10 sensor driver");
MODULE_LICENSE("GPL v2");
