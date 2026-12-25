// SPDX-License-Identifier: GPL-2.0
// Copyright (c) 2022 Intel Corporation.

#include <linux/acpi.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <media/v4l2-common.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fwnode.h>

#include "ov-camera-frame-interval.h"

#if IS_BUILTIN(CONFIG_VIDEO_OV08D10) && IS_BUILTIN(CONFIG_SM_CAMCC_7675)
#include "ov-camera-antibanding.h"
#include "uke-front-camera-resources.h"
#define OV08D10_UKE
#endif
#if defined(OV08D10_UKE) && IS_ENABLED(CONFIG_UKE_CAMERA_FLICKER)
#include <media/uke-camera-flicker.h>
#define OV08D10_UKE_FLICKER
#endif

#define OV08D10_SCLK			144000000ULL
#define OV08D10_ROWCLK			36000
#define OV08D10_DATA_LANES		2
#define OV08D10_RGB_DEPTH		10

#define OV08D10_REG_PAGE		0xfd
#define OV08D10_REG_GLOBAL_EFFECTIVE		0x01
#define OV08D10_REG_CHIP_ID_0		0x00
#define OV08D10_REG_CHIP_ID_1		0x01
#define OV08D10_ID_MASK			GENMASK(15, 0)
#define OV08D10_CHIP_ID			0x5608

#define OV08D10_REG_MODE_SELECT		0xa0
#define OV08D10_MODE_STANDBY		0x00
#define OV08D10_MODE_STREAMING		0x01

/* vertical-timings from sensor */
#define OV08D10_REG_VTS_H		0x05
#define OV08D10_REG_VTS_L		0x06
#define OV08D10_VTS_MAX			0x7fff

/* Exposure controls from sensor */
#define OV08D10_REG_EXPOSURE_H		0x02
#define OV08D10_REG_EXPOSURE_M		0x03
#define OV08D10_REG_EXPOSURE_L		0x04
#define	OV08D10_EXPOSURE_MIN		6
#define OV08D10_EXPOSURE_MAX_MARGIN	6
#define	OV08D10_EXPOSURE_STEP		1

/* Analog gain controls from sensor */
#define OV08D10_REG_ANALOG_GAIN		0x24
#define	OV08D10_ANAL_GAIN_MIN		128
/* From 15.5x (register 0xf8) on the sensor adds strong column noise. */
#define	OV08D10_ANAL_GAIN_MAX		1920
#define	OV08D10_ANAL_GAIN_STEP		1
#define OV08D10_ANAL_GAIN_SHIFT		3

/* Digital gain controls from sensor */
#define OV08D10_REG_MWB_DGAIN_C		0x21
#define OV08D10_REG_MWB_DGAIN_F		0x22
#define OV08D10_DGTL_GAIN_MIN		0
#define OV08D10_DGTL_GAIN_MAX		4095
#define OV08D10_DGTL_GAIN_STEP		1
#define OV08D10_DGTL_GAIN_DEFAULT	1024
#define OV08D10_DGTL_GAIN_SHIFT		1

/* Test Pattern Control */
#define OV08D10_REG_TEST_PATTERN		0x12
#define OV08D10_TEST_PATTERN_ENABLE		0x01
#define OV08D10_TEST_PATTERN_DISABLE		0x00

/* Flip Mirror Controls from sensor */
#define OV08D10_REG_FLIP_OPT			0x32
#define OV08D10_REG_FLIP_MASK			0x3

/* Native coordinates from the OV08D10 reference register sets. */
#define OV08D10_NATIVE_WIDTH			3288
#define OV08D10_NATIVE_HEIGHT			2476
#define OV08D10_PIXEL_ARRAY_LEFT		4
#define OV08D10_PIXEL_ARRAY_TOP			8
#define OV08D10_PIXEL_ARRAY_WIDTH		3280
#define OV08D10_PIXEL_ARRAY_HEIGHT		2464

#define to_ov08d10(_sd)		container_of(_sd, struct ov08d10, sd)

struct ov08d10_reg {
	u8 address;
	u8 val;
};

struct ov08d10_reg_list {
	u32 num_of_regs;
	const struct ov08d10_reg *regs;
};

static const u32 ov08d10_xvclk_freqs[] = {
	19200000,
	24000000
};

struct ov08d10_link_freq_config {
	const struct ov08d10_reg_list reg_list[ARRAY_SIZE(ov08d10_xvclk_freqs)];
};

struct ov08d10_mode {
	/* Frame width in pixels */
	u32 width;

	/* Frame height in pixels */
	u32 height;

	/* Horizontal timing size */
	u32 hts;

	/* Default vertical timing size */
	u32 vts_def;

	/* Min vertical timing size */
	u32 vts_min;

	/* Reference frame length for the legacy shutter conversion. */
	u32 legacy_exposure_vts;

	/* Convert V4L2 blanking lines to the sensor's blanking counter. */
	u32 exposure_scale;
	u32 vblank_scale;
	u32 vblank_offset;
	u8 vblank_step;
	u8 exposure_margin;

	/* Link frequency needed for this resolution */
	u32 link_freq_index;

	/* Sensor register settings for this resolution */
	const struct ov08d10_reg_list reg_list;
	const struct ov08d10_reg_list window_regs;

	/* Number of data lanes */
	u8 data_lanes;

	/* Analogue crop rectangle, in native sensor coordinates. */
	struct v4l2_rect crop;
};

/* 3280x2460, 3264x2448 need 720Mbps/lane, 2 lanes - 19.2 MHz */
static const struct ov08d10_reg mipi_data_rate_720mbps_19_2[] = {
	{0xfd, 0x00},
	{0x11, 0x2a},
	{0x14, 0x43},
	{0x1a, 0x04},
	{0x1b, 0xe1},
	{0x1e, 0x13},
	{0xb7, 0x02}
};

/* 1632x1224 needs 360Mbps/lane, 2 lanes - 19.2 MHz */
static const struct ov08d10_reg mipi_data_rate_360mbps_19_2[] = {
	{0xfd, 0x00},
	{0x1a, 0x04},
	{0x1b, 0xe1},
	{0x1d, 0x00},
	{0x1c, 0x19},
	{0x11, 0x2a},
	{0x14, 0x54},
	{0x1e, 0x13},
	{0xb7, 0x02}
};

/* 3280x2460, 3264x2448 need 720Mbps/lane, 2 lanes - 24 MHz */
static const struct ov08d10_reg mipi_data_rate_720mbps_24_0[] = {
	{0xfd, 0x00},
	{0x11, 0x2a},
	{0x14, 0x43},
	{0x1a, 0x04},
	{0x1b, 0xb4},
	{0x1e, 0x13},
	{0xb7, 0x02}
};

/* 1632x1224 needs 360Mbps/lane, 2 lanes - 24 MHz */
static const struct ov08d10_reg mipi_data_rate_360mbps_24_0[] = {
	{0xfd, 0x00},
	{0x1a, 0x04},
	{0x1b, 0xb4},
	{0x1d, 0x00},
	{0x1c, 0x19},
	{0x11, 0x2a},
	{0x14, 0x54},
	{0x1e, 0x13},
	{0xb7, 0x02}
};

static const struct ov08d10_reg lane_2_mode_3280x2460[] = {
	/* 3280x2460 resolution */
	{0xfd, 0x01},
	{0x12, 0x00},
	{0x03, 0x12},
	{0x04, 0x58},
	{0x07, 0x05},
	{0x21, 0x02},
	{0x24, 0x30},
	{0x33, 0x03},
	{0x01, 0x03},
	{0x19, 0x10},
	{0x42, 0x55},
	{0x43, 0x00},
	{0x47, 0x07},
	{0x48, 0x08},
	{0xb2, 0x7f},
	{0xb3, 0x7b},
	{0xbd, 0x08},
	{0xd2, 0x57},
	{0xd3, 0x10},
	{0xd4, 0x08},
	{0xd5, 0x08},
	{0xd6, 0x06},
	{0xb1, 0x00},
	{0xb4, 0x00},
	{0xb7, 0x0a},
	{0xbc, 0x44},
	{0xbf, 0x48},
	{0xc1, 0x10},
	{0xc3, 0x24},
	{0xc8, 0x03},
	{0xc9, 0xf8},
	{0xe1, 0x33},
	{0xe2, 0xbb},
	{0x51, 0x0c},
	{0x52, 0x0a},
	{0x57, 0x8c},
	{0x59, 0x09},
	{0x5a, 0x08},
	{0x5e, 0x10},
	{0x60, 0x02},
	{0x6d, 0x5c},
	{0x76, 0x16},
	{0x7c, 0x11},
	{0x90, 0x28},
	{0x91, 0x16},
	{0x92, 0x1c},
	{0x93, 0x24},
	{0x95, 0x48},
	{0x9c, 0x06},
	{0xca, 0x0c},
	{0xce, 0x0d},
	{0xfd, 0x01},
	{0xc0, 0x00},
	{0xdd, 0x18},
	{0xde, 0x19},
	{0xdf, 0x32},
	{0xe0, 0x70},
	{0xfd, 0x01},
	{0xc2, 0x05},
	{0xd7, 0x88},
	{0xd8, 0x77},
	{0xd9, 0x00},
	{0xfd, 0x07},
	{0x00, 0xf8},
	{0x01, 0x2b},
	{0x05, 0x40},
	{0x08, 0x06},
	{0x09, 0x11},
	{0x28, 0x6f},
	{0x2a, 0x20},
	{0x2b, 0x05},
	{0x5e, 0x10},
	{0x52, 0x00},
	{0x53, 0x7c},
	{0x54, 0x00},
	{0x55, 0x7c},
	{0x56, 0x00},
	{0x57, 0x7c},
	{0x58, 0x00},
	{0x59, 0x7c},
	{0xfd, 0x02},
	{0x9a, 0x30},
	{0xa8, 0x02},
	{0xfd, 0x02},
	{0xa1, 0x00},
	{0xa2, 0x09},
	{0xa3, 0x9c},
	{0xa5, 0x00},
	{0xa6, 0x0c},
	{0xa7, 0xd0},
	{0xfd, 0x00},
	{0x24, 0x01},
	{0xc0, 0x16},
	{0xc1, 0x08},
	{0xc2, 0x30},
	{0x8e, 0x0c},
	{0x8f, 0xd0},
	{0x90, 0x09},
	{0x91, 0x9c},
	{0xfd, 0x05},
	{0x04, 0x40},
	{0x07, 0x00},
	{0x0d, 0x01},
	{0x0f, 0x01},
	{0x10, 0x00},
	{0x11, 0x00},
	{0x12, 0x0c},
	{0x13, 0xcf},
	{0x14, 0x00},
	{0x15, 0x00},
	{0xfd, 0x00},
	{0x20, 0x0f},
	{0xe7, 0x03},
	{0xe7, 0x00}
};

static const struct ov08d10_reg lane_2_mode_3264_prefix[] = {
	{0xfd, 0x01},
	{0x12, 0x00},
	{0x03, 0x12},
	{0x04, 0x58},
	{0x07, 0x05},
	{0x21, 0x02},
	{0x24, 0x30},
	{0x33, 0x03},
	{0x01, 0x03},
	{0x19, 0x10},
	{0x42, 0x55},
	{0x43, 0x00},
	{0x47, 0x07},
	{0x48, 0x08},
	{0xb2, 0x7f},
	{0xb3, 0x7b},
	{0xbd, 0x08},
	{0xd2, 0x57},
	{0xd3, 0x10},
	{0xd4, 0x08},
	{0xd5, 0x08},
	{0xd6, 0x06},
	{0xb1, 0x00},
	{0xb4, 0x00},
	{0xb7, 0x0a},
	{0xbc, 0x44},
	{0xbf, 0x48},
	{0xc1, 0x10},
	{0xc3, 0x24},
	{0xc8, 0x03},
	{0xc9, 0xf8},
	{0xe1, 0x33},
	{0xe2, 0xbb},
	{0x51, 0x0c},
	{0x52, 0x0a},
	{0x57, 0x8c},
	{0x59, 0x09},
	{0x5a, 0x08},
	{0x5e, 0x10},
	{0x60, 0x02},
	{0x6d, 0x5c},
	{0x76, 0x16},
	{0x7c, 0x11},
	{0x90, 0x28},
	{0x91, 0x16},
	{0x92, 0x1c},
	{0x93, 0x24},
	{0x95, 0x48},
	{0x9c, 0x06},
	{0xca, 0x0c},
	{0xce, 0x0d},
	{0xfd, 0x01},
	{0xc0, 0x00},
	{0xdd, 0x18},
	{0xde, 0x19},
	{0xdf, 0x32},
	{0xe0, 0x70},
	{0xfd, 0x01},
	{0xc2, 0x05},
	{0xd7, 0x88},
	{0xd8, 0x77},
	{0xd9, 0x00},
	{0xfd, 0x07},
	{0x00, 0xf8},
	{0x01, 0x2b},
	{0x05, 0x40},
	{0x08, 0x06},
	{0x09, 0x11},
	{0x28, 0x6f},
	{0x2a, 0x20},
	{0x2b, 0x05},
	{0x5e, 0x10},
	{0x52, 0x00},
	{0x53, 0x7c},
	{0x54, 0x00},
	{0x55, 0x7c},
	{0x56, 0x00},
	{0x57, 0x7c},
	{0x58, 0x00},
	{0x59, 0x7c},
	{0xfd, 0x02},
	{0x9a, 0x30},
	{0xa8, 0x02},
};

static const struct ov08d10_reg lane_2_window_3264x2448[] = {
	{0xfd, 0x02},
	{0xa1, 0x08},
	{0xa2, 0x09},
	{0xa3, 0x90},
	{0xa5, 0x08},
	{0xa6, 0x0c},
	{0xa7, 0xc0},
	{0xfd, 0x00},
	{0x24, 0x01},
	{0xc0, 0x16},
	{0xc1, 0x08},
	{0xc2, 0x30},
	{0x8e, 0x0c},
	{0x8f, 0xc0},
	{0x90, 0x09},
	{0x91, 0x90},
};

/* The fitted 16:9 window changes the banked start and height fields. */
static const struct ov08d10_reg uke_window_3264x1836[] = {
	{0xfd, 0x02},
	{0xa0, 0x01},
	{0xa1, 0x3a},
	{0xa2, 0x07},
	{0xa3, 0x2c},
	{0xa5, 0x08},
	{0xa6, 0x0c},
	{0xa7, 0xc0},
	{0xfd, 0x00},
	{0x24, 0x01},
	{0xc0, 0x16},
	{0xc1, 0x08},
	{0xc2, 0x30},
	{0x8e, 0x0c},
	{0x8f, 0xc0},
	{0x90, 0x07},
	{0x91, 0x2c},
};

static const struct ov08d10_reg lane_2_mode_3264_suffix_regs[] = {
	{0xfd, 0x05},
	{0x04, 0x40},
	{0x07, 0x00},
	{0x0d, 0x01},
	{0x0f, 0x01},
	{0x10, 0x00},
	{0x11, 0x00},
	{0x12, 0x0c},
	{0x13, 0xcf},
	{0x14, 0x00},
	{0x15, 0x00},
	{0xfd, 0x00},
	{0x20, 0x0f},
	{0xe7, 0x03},
	{0xe7, 0x00}
};

static const struct ov08d10_reg_list lane_2_mode_3264_suffix = {
	.num_of_regs = ARRAY_SIZE(lane_2_mode_3264_suffix_regs),
	.regs = lane_2_mode_3264_suffix_regs,
};

static const struct ov08d10_reg lane_2_mode_1632x1224[] = {
	/* 1640x1232 resolution */
	{0xfd, 0x01},
	{0x1a, 0x0a},
	{0x1b, 0x08},
	{0x2a, 0x01},
	{0x2b, 0x9a},
	{0xfd, 0x01},
	{0x12, 0x00},
	{0x03, 0x05},
	{0x04, 0xe2},
	{0x07, 0x05},
	{0x21, 0x02},
	{0x24, 0x30},
	{0x31, 0x06},
	{0x33, 0x03},
	{0x01, 0x03},
	{0x19, 0x10},
	{0x42, 0x55},
	{0x43, 0x00},
	{0x47, 0x07},
	{0x48, 0x08},
	{0xb2, 0x7f},
	{0xb3, 0x7b},
	{0xbd, 0x08},
	{0xd2, 0x57},
	{0xd3, 0x10},
	{0xd4, 0x08},
	{0xd5, 0x08},
	{0xd6, 0x06},
	{0xb1, 0x00},
	{0xb4, 0x00},
	{0xb7, 0x0a},
	{0xbc, 0x44},
	{0xbf, 0x48},
	{0xc1, 0x10},
	{0xc3, 0x24},
	{0xc8, 0x03},
	{0xc9, 0xf8},
	{0xe1, 0x33},
	{0xe2, 0xbb},
	{0x51, 0x0c},
	{0x52, 0x0a},
	{0x57, 0x8c},
	{0x59, 0x09},
	{0x5a, 0x08},
	{0x5e, 0x10},
	{0x60, 0x02},
	{0x6d, 0x5c},
	{0x76, 0x16},
	{0x7c, 0x1a},
	{0x90, 0x28},
	{0x91, 0x16},
	{0x92, 0x1c},
	{0x93, 0x24},
	{0x95, 0x48},
	{0x9c, 0x06},
	{0xca, 0x0c},
	{0xce, 0x0d},
	{0xfd, 0x01},
	{0xc0, 0x00},
	{0xdd, 0x18},
	{0xde, 0x19},
	{0xdf, 0x32},
	{0xe0, 0x70},
	{0xfd, 0x01},
	{0xc2, 0x05},
	{0xd7, 0x88},
	{0xd8, 0x77},
	{0xd9, 0x00},
	{0xfd, 0x07},
	{0x00, 0xf8},
	{0x01, 0x2b},
	{0x05, 0x40},
	{0x08, 0x03},
	{0x09, 0x08},
	{0x28, 0x6f},
	{0x2a, 0x20},
	{0x2b, 0x05},
	{0x2c, 0x01},
	{0x50, 0x02},
	{0x51, 0x03},
	{0x5e, 0x00},
	{0x52, 0x00},
	{0x53, 0x7c},
	{0x54, 0x00},
	{0x55, 0x7c},
	{0x56, 0x00},
	{0x57, 0x7c},
	{0x58, 0x00},
	{0x59, 0x7c},
	{0xfd, 0x02},
	{0x9a, 0x30},
	{0xa8, 0x02},
	{0xfd, 0x02},
	{0xa9, 0x04},
	{0xaa, 0xd0},
	{0xab, 0x06},
	{0xac, 0x68},
	{0xa1, 0x04},
	{0xa2, 0x04},
	{0xa3, 0xc8},
	{0xa5, 0x04},
	{0xa6, 0x06},
	{0xa7, 0x60},
	{0xfd, 0x05},
	{0x06, 0x80},
	{0x18, 0x06},
	{0x19, 0x68},
	{0xfd, 0x00},
	{0x24, 0x01},
	{0xc0, 0x16},
	{0xc1, 0x08},
	{0xc2, 0x30},
	{0x8e, 0x06},
	{0x8f, 0x60},
	{0x90, 0x04},
	{0x91, 0xc8},
	{0x93, 0x0e},
	{0x94, 0x77},
	{0x95, 0x77},
	{0x96, 0x10},
	{0x98, 0x88},
	{0x9c, 0x1a},
	{0xfd, 0x05},
	{0x04, 0x40},
	{0x07, 0x99},
	{0x0d, 0x03},
	{0x0f, 0x03},
	{0x10, 0x00},
	{0x11, 0x00},
	{0x12, 0x0c},
	{0x13, 0xcf},
	{0x14, 0x00},
	{0x15, 0x00},
	{0xfd, 0x00},
	{0x20, 0x0f},
	{0xe7, 0x03},
	{0xe7, 0x00},
};

static const char * const ov08d10_test_pattern_menu[] = {
	"Disabled",
	"Standard Color Bar",
};

static const char *const ov08d10_supply_names[] = {
	"dovdd",	/* Digital I/O power */
	"avdd",		/* Analog power */
	"dvdd",		/* Digital core power */
};

struct ov08d10 {
	struct device *dev;
	struct clk *clk;
	struct reset_control *reset;
	struct regulator_bulk_data supplies[ARRAY_SIZE(ov08d10_supply_names)];
	u8 xvclk_index;

	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_ctrl_handler ctrl_handler;

	/* V4L2 Controls */
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *vflip;
	struct v4l2_ctrl *hflip;
	struct v4l2_ctrl *exposure;

	/* Current mode */
	const struct ov08d10_mode *cur_mode;

	/* To serialize asynchronous callbacks */
	struct mutex mutex;

	/* lanes index */
	u8 nlanes;

	const struct ov08d10_lane_cfg *priv_lane;
	u8 modes_size;
#ifdef OV08D10_UKE
	struct uke_front_sensor_power *uke_power;
	struct v4l2_ctrl *exposure_cluster[2];
	u32 flicker_hz;
#ifdef OV08D10_UKE_FLICKER
	struct uke_camera_flicker_client *flicker;
#endif
	bool uke_streaming;
#endif
};

struct ov08d10_lane_cfg {
	const s64 link_freq_menu[2];
	const struct ov08d10_link_freq_config link_freq_configs[2];
	const struct ov08d10_mode sp_modes[4];
};

static const struct ov08d10_lane_cfg lane_cfg_2 = {
	{
		720000000,
		360000000,
	},
	{{
		.reg_list = {
		{
			.num_of_regs =
				ARRAY_SIZE(mipi_data_rate_720mbps_19_2),
			.regs = mipi_data_rate_720mbps_19_2,
		},
		{
			.num_of_regs =
				ARRAY_SIZE(mipi_data_rate_720mbps_24_0),
			.regs = mipi_data_rate_720mbps_24_0,
		}}
	},
	{
		.reg_list = {
		{
			.num_of_regs =
				ARRAY_SIZE(mipi_data_rate_360mbps_19_2),
			.regs = mipi_data_rate_360mbps_19_2,
		},
		{
			.num_of_regs =
				ARRAY_SIZE(mipi_data_rate_360mbps_24_0),
			.regs = mipi_data_rate_360mbps_24_0,
		}}
	}},
	{{
		.width = 3280,
		.height = 2460,
		.hts = 1840,
		.vts_def = 2504,
		.vts_min = 2504,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(lane_2_mode_3280x2460),
			.regs = lane_2_mode_3280x2460,
		},
		.link_freq_index = 0,
		.data_lanes = 2,
		.crop = { .left = 4, .top = 8, .width = 3280, .height = 2460 },
	},
	{
		.width = 3264,
		.height = 2448,
		.hts = 1840,
		.vts_def = 2504,
		.vts_min = 2504,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(lane_2_mode_3264_prefix),
			.regs = lane_2_mode_3264_prefix,
		},
		.window_regs = {
			.num_of_regs = ARRAY_SIZE(lane_2_window_3264x2448),
			.regs = lane_2_window_3264x2448,
		},
		.link_freq_index = 0,
		.data_lanes = 2,
		.crop = { .left = 12, .top = 16, .width = 3264, .height = 2448 },
	},
	{
		.width = 1632,
		.height = 1224,
		.hts = 1912,
		.vts_def = 3736,
		.vts_min = 3736,
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(lane_2_mode_1632x1224),
			.regs = lane_2_mode_1632x1224,
		},
		.link_freq_index = 1,
		.data_lanes = 2,
		.crop = { .left = 12, .top = 16, .width = 3264, .height = 2448 },
	},
	/* Uke only. Keep this entry last for generic two-lane sensors. */
	{
		.width = 3264,
		.height = 1836,
		.hts = 1840,
		.vts_def = 2608,
		.vts_min = 2608,
		/* The fitted counter counts half output lines on full-width modes. */
		.exposure_scale = 2,
		.vblank_scale = 2,
		.vblank_offset = 2 * (2504 - 1836),
		.reg_list = {
			.num_of_regs = ARRAY_SIZE(lane_2_mode_3264_prefix),
			.regs = lane_2_mode_3264_prefix,
		},
		.window_regs = {
			.num_of_regs = ARRAY_SIZE(uke_window_3264x1836),
			.regs = uke_window_3264x1836,
		},
		.link_freq_index = 0,
		.data_lanes = 2,
		.crop = { .left = 12, .top = 322, .width = 3264, .height = 1836 },
	}}
};

#ifdef OV08D10_UKE
/*
 * In the inherited 3280-wide readout, the fitted sensor period is
 * 2504 + counter / 2 image lines at short exposure. Preserve the
 * existing default counter (44) and legacy shutter reference (2504).
 */
static const struct ov08d10_mode ov08d10_uke_3280_mode = {
	.width = 3280,
	.height = 2460,
	.hts = 1840,
	.vts_def = 2526,
	.vts_min = 2526,
	.legacy_exposure_vts = 2504,
	.vblank_scale = 2,
	.vblank_offset = 2 * (2504 - 2460),
	.reg_list = {
		.num_of_regs = ARRAY_SIZE(lane_2_mode_3280x2460),
		.regs = lane_2_mode_3280x2460,
	},
	.link_freq_index = 0,
	.data_lanes = 2,
	.crop = { .left = 4, .top = 8, .width = 3280, .height = 2460 },
};

/*
 * The fitted full-width period in output lines is 2504 + counter / 2.
 * The OEM default counter of 0xd0 gives 2608 lines in both aspect ratios.
 */
static const struct ov08d10_mode ov08d10_uke_full_mode = {
	.width = 3264,
	.height = 2448,
	.hts = 1840,
	.vts_def = 2608,
	.vts_min = 2608,
	.exposure_scale = 2,
	.vblank_scale = 2,
	.vblank_offset = 2 * (2504 - 2448),
	.reg_list = {
		.num_of_regs = ARRAY_SIZE(lane_2_mode_3264_prefix),
		.regs = lane_2_mode_3264_prefix,
	},
	.window_regs = {
		.num_of_regs = ARRAY_SIZE(lane_2_window_3264x2448),
		.regs = lane_2_window_3264x2448,
	},
	.link_freq_index = 0,
	.data_lanes = 2,
	.crop = { .left = 12, .top = 16, .width = 3264, .height = 2448 },
};

/*
 * In the fitted binned mode the physical period is (2504 + counter)
 * sensor rows. The sensor counts two of those rows per V4L2 image line.
 */
static const struct ov08d10_mode ov08d10_uke_binned_mode = {
	.width = 1632,
	.height = 1224,
	.hts = 1912,
	.vts_def = 2508,
	/* Fitted binning uses four-line periods and half-line shutter units. */
	.vts_min = 1252,
	.exposure_scale = 2,
	.exposure_margin = 21,
	.vblank_step = 4,
	.vblank_scale = 2,
	.vblank_offset = 2504 - 2 * 1224,
	.reg_list = {
		.num_of_regs = ARRAY_SIZE(lane_2_mode_1632x1224),
		.regs = lane_2_mode_1632x1224,
	},
	.link_freq_index = 1,
	.data_lanes = 2,
	.crop = { .left = 12, .top = 16, .width = 3264, .height = 2448 },
};
#endif

static const struct ov08d10_mode *
ov08d10_resolve_mode(const struct ov08d10 *ov08d10,
		    const struct ov08d10_mode *mode)
{
#ifdef OV08D10_UKE
	if (ov08d10->uke_power) {
		if (mode->reg_list.regs == lane_2_mode_3280x2460)
			return &ov08d10_uke_3280_mode;
		if (mode->reg_list.regs == lane_2_mode_1632x1224)
			return &ov08d10_uke_binned_mode;
		if (mode->window_regs.regs == lane_2_window_3264x2448)
			return &ov08d10_uke_full_mode;
	}
#endif
	return mode;
}

static u32 ov08d10_vblank_max(const struct ov08d10_mode *mode)
{
	u32 max = OV08D10_VTS_MAX - mode->height;
	u32 min = mode->vts_min - mode->height;

	if (mode->vblank_scale)
		max = (max + mode->vblank_offset) / mode->vblank_scale;

	return min + rounddown(max - min, mode->vblank_step ?: 1);
}

static u32 ov08d10_vblank_counter(const struct ov08d10_mode *mode, u32 vblank)
{
	return vblank * (mode->vblank_scale ?: 1) - mode->vblank_offset;
}

static u32 ov08d10_exposure_ref_vts(const struct ov08d10_mode *mode)
{
	return mode->legacy_exposure_vts ?: mode->vts_def;
}

static u32 ov08d10_exposure_max(const struct ov08d10_mode *mode, u32 vblank)
{
	u32 frame_lines = mode->height + vblank;
	u32 added_lines = mode->vts_def - ov08d10_exposure_ref_vts(mode);

	return frame_lines - added_lines -
		(mode->exposure_margin ?: OV08D10_EXPOSURE_MAX_MARGIN);
}

static void ov08d10_update_exposure_range(struct ov08d10 *ov08d10, u32 vblank)
{
	u32 maximum = ov08d10_exposure_max(ov08d10->cur_mode, vblank);

	__v4l2_ctrl_modify_range(ov08d10->exposure, ov08d10->exposure->minimum,
				 maximum, ov08d10->exposure->step, maximum);
}

static u32 ov08d10_get_format_code(struct ov08d10 *ov08d10)
{
	static const u32 codes[2][2] = {
		{ MEDIA_BUS_FMT_SBGGR10_1X10, MEDIA_BUS_FMT_SGBRG10_1X10 },
		{ MEDIA_BUS_FMT_SGRBG10_1X10, MEDIA_BUS_FMT_SRGGB10_1X10 },
	};

	return codes[ov08d10->vflip->val][ov08d10->hflip->val];
}

static unsigned int ov08d10_modes_num(const struct ov08d10 *ov08d10)
{
	unsigned int i, count = 0;

	for (i = 0; i < ARRAY_SIZE(ov08d10->priv_lane->sp_modes); i++) {
		if (ov08d10->priv_lane->sp_modes[i].width == 0)
			break;
		count++;
	}

	return count;
}

static u64 to_rate(const s64 *link_freq_menu,
		   u32 f_index, u8 nlanes)
{
	u64 pixel_rate = link_freq_menu[f_index] * 2 * nlanes;

	do_div(pixel_rate, OV08D10_RGB_DEPTH);

	return pixel_rate;
}

static u64 to_pixels_per_line(const s64 *link_freq_menu, u32 hts,
			      u32 f_index, u8 nlanes)
{
	u64 ppl = hts * to_rate(link_freq_menu, f_index, nlanes);

	do_div(ppl, OV08D10_SCLK);

	return ppl;
}

static int ov08d10_write_reg_list(struct ov08d10 *ov08d10,
				  const struct ov08d10_reg_list *r_list)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	unsigned int i;
	int ret;

	for (i = 0; i < r_list->num_of_regs; i++) {
		ret = i2c_smbus_write_byte_data(client, r_list->regs[i].address,
						r_list->regs[i].val);
		if (ret) {
			dev_err_ratelimited(ov08d10->dev,
					    "failed to write reg 0x%2.2x. error = %d\n",
					    r_list->regs[i].address, ret);
			return ret;
		}
	}

	return 0;
}

static int ov08d10_update_analog_gain(struct ov08d10 *ov08d10, u32 a_gain)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u8 val;
	int ret;

	val = (a_gain >> OV08D10_ANAL_GAIN_SHIFT) & 0xff;
	/* CIS control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	/* update AGAIN */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_ANALOG_GAIN, val);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

static int ov08d10_update_digital_gain(struct ov08d10 *ov08d10, u32 d_gain)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u8 val;
	int ret;

	d_gain >>= OV08D10_DGTL_GAIN_SHIFT;
	/* CIS control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	val = ((d_gain >> 8) & 0x3F);
	/* update DGAIN */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_MWB_DGAIN_C, val);
	if (ret < 0)
		return ret;

	val = d_gain & 0xFF;
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_MWB_DGAIN_F, val);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

static int ov08d10_set_exposure(struct ov08d10 *ov08d10, u32 exposure, u32 optical_hz)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	const struct ov08d10_mode *mode = ov08d10->cur_mode;
	u8 val;
	int ret;

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	if (mode->exposure_scale) {
#ifdef OV08D10_UKE
		if (optical_hz) {
			const s64 *freqs = ov08d10->priv_lane->link_freq_menu;
			u32 rate = to_rate(freqs, mode->link_freq_index,
					   mode->data_lanes);
			u32 length = to_pixels_per_line(freqs, mode->hts,
							mode->link_freq_index,
							mode->data_lanes);
			exposure = ov_camera_antibanding_lines(exposure, rate,
							       length, optical_hz);
		}
#endif
		/* Fitted scaled modes count two exposure units per image line. */
		exposure *= mode->exposure_scale;
	} else {
		u8 hts_h, hts_l;
		u32 hts, exp_cal;

		ret = i2c_smbus_read_byte_data(client, 0x37);
		if (ret < 0)
			return ret;
		hts_h = ret;
		ret = i2c_smbus_read_byte_data(client, 0x38);
		if (ret < 0)
			return ret;
		hts_l = ret;
		hts = ((hts_h << 8) | (hts_l));
		if (!hts)
			return -EINVAL;
		exp_cal = 66 * OV08D10_ROWCLK / hts;
		exposure = exposure * exp_cal /
			   (ov08d10_exposure_ref_vts(mode) - OV08D10_EXPOSURE_MAX_MARGIN);
		/* CIS control registers */
		ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
		if (ret < 0)
			return ret;
	}

	/* update exposure */
	val = ((exposure >> 16) & 0xFF);
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_EXPOSURE_H, val);
	if (ret < 0)
		return ret;

	val = ((exposure >> 8) & 0xFF);
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_EXPOSURE_M, val);
	if (ret < 0)
		return ret;

	val = exposure & 0xFF;
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_EXPOSURE_L, val);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

static int ov08d10_set_vblank(struct ov08d10 *ov08d10, u32 vblank)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u8 val;
	int ret;

	vblank = ov08d10_vblank_counter(ov08d10->cur_mode, vblank);

	/* CIS control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	val = ((vblank >> 8) & 0xFF);
	/* update vblank */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_VTS_H, val);
	if (ret < 0)
		return ret;

	val = vblank & 0xFF;
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_VTS_L, val);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

static int ov08d10_test_pattern(struct ov08d10 *ov08d10, u32 pattern)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u8 val;
	int ret;

	if (pattern)
		val = OV08D10_TEST_PATTERN_ENABLE;
	else
		val = OV08D10_TEST_PATTERN_DISABLE;

	/* CIS control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	ret = i2c_smbus_write_byte_data(client,
					OV08D10_REG_TEST_PATTERN, val);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

static int ov08d10_set_ctrl_flip(struct ov08d10 *ov08d10, u32 ctrl_val)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u8 val;
	int ret;

	/* System control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	ret = i2c_smbus_read_byte_data(client, OV08D10_REG_FLIP_OPT);
	if (ret < 0)
		return ret;

	val = (ret & ~OV08D10_REG_FLIP_MASK) |
	      (ctrl_val & OV08D10_REG_FLIP_MASK);

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		return ret;

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_FLIP_OPT, val);

	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client,
					 OV08D10_REG_GLOBAL_EFFECTIVE, 0x01);
}

#ifdef OV08D10_UKE_FLICKER
static int ov08d10_flicker_exposure(void *context, u32 hz, bool pending_exposure)
{
	struct ov08d10 *sensor = context;
	struct v4l2_ctrl *exposure = sensor->exposure;
	int ret;

	ret = ov08d10_set_exposure(sensor, pending_exposure ? exposure->val : exposure->cur.val, hz);
	if (!ret)
		sensor->flicker_hz = hz;
	return ret;
}

static int ov08d10_flicker_attach(struct ov08d10 *sensor)
{
	const struct uke_camera_flicker_sensor route = {
		.control_lock = &sensor->mutex,
		.context = sensor,
		.set_frequency = ov08d10_flicker_exposure,
	};
	struct uke_camera_flicker_client *client;
	int ret;

	client = uke_camera_flicker_get(sensor->dev);
	if (IS_ERR_OR_NULL(client))
		return PTR_ERR_OR_ZERO(client);
	ret = client->ops->attach(client->controller, UKE_FLICKER_FRONT, &route);
	if (!ret)
		sensor->flicker = client;
	return ret;
}

static void ov08d10_flicker_detach(struct ov08d10 *sensor)
{
	if (!sensor->flicker)
		return;
	mutex_lock(&sensor->mutex);
	sensor->flicker->ops->detach(sensor->flicker->controller, UKE_FLICKER_FRONT);
	sensor->flicker = NULL;
	mutex_unlock(&sensor->mutex);
}
#endif

static int ov08d10_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov08d10 *ov08d10 = container_of(ctrl->handler,
					     struct ov08d10, ctrl_handler);
	u32 optical_hz = 0;
	int ret;

#ifdef OV08D10_UKE
	if (ctrl->id == V4L2_CID_EXPOSURE && ov08d10->exposure_cluster[1]) {
		struct v4l2_ctrl *frequency = ov08d10->exposure_cluster[1];

#ifdef OV08D10_UKE_FLICKER
		if (ov08d10->flicker && frequency->is_new && frequency->val != frequency->cur.val)
			return ov08d10->flicker->ops->set_policy(ov08d10->flicker->controller,
							      UKE_FLICKER_FRONT, frequency->val);
#endif
		optical_hz = frequency->val == V4L2_CID_POWER_LINE_FREQUENCY_AUTO ?
			ov08d10->flicker_hz : ov_camera_antibanding_optical_hz(frequency->val);
	}
#endif
	/* Propagate change of current control to all related controls */
	if (ctrl->id == V4L2_CID_VBLANK)
		ov08d10_update_exposure_range(ov08d10, ctrl->val);

	/* V4L2 control values will be applied only when power is already up */
	if (!pm_runtime_get_if_in_use(ov08d10->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_ANALOGUE_GAIN:
		ret = ov08d10_update_analog_gain(ov08d10, ctrl->val);
		break;

	case V4L2_CID_DIGITAL_GAIN:
		ret = ov08d10_update_digital_gain(ov08d10, ctrl->val);
		break;

	case V4L2_CID_EXPOSURE:
		ret = ov08d10_set_exposure(ov08d10, ctrl->val, optical_hz);
		break;

	case V4L2_CID_VBLANK:
		ret = ov08d10_set_vblank(ov08d10, ctrl->val);
		break;

	case V4L2_CID_TEST_PATTERN:
		ret = ov08d10_test_pattern(ov08d10, ctrl->val);
		break;

	case V4L2_CID_HFLIP:
	case V4L2_CID_VFLIP:
		ret = ov08d10_set_ctrl_flip(ov08d10,
					    ov08d10->hflip->val |
					    ov08d10->vflip->val << 1);
		break;

	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(ov08d10->dev);

	return ret;
}

static const struct v4l2_ctrl_ops ov08d10_ctrl_ops = {
	.s_ctrl = ov08d10_set_ctrl,
};

static int ov08d10_init_controls(struct ov08d10 *ov08d10)
{
	struct v4l2_ctrl_handler *ctrl_hdlr;
	unsigned int again_step = OV08D10_ANAL_GAIN_STEP;
	unsigned int dgain_step = OV08D10_DGTL_GAIN_STEP;
	unsigned int dgain_max = OV08D10_DGTL_GAIN_MAX;
	u8 link_freq_size;
	s64 exposure_max;
	s64 vblank_def;
	s64 vblank_min;
	s64 h_blank;
	s64 pixel_rate_max;
	const struct ov08d10_mode *mode;
	int ret;

	ctrl_hdlr = &ov08d10->ctrl_handler;
	ret = v4l2_ctrl_handler_init(ctrl_hdlr, 8);
	if (ret)
		return ret;

	ctrl_hdlr->lock = &ov08d10->mutex;
	link_freq_size = ARRAY_SIZE(ov08d10->priv_lane->link_freq_menu);
	ov08d10->link_freq =
		v4l2_ctrl_new_int_menu(ctrl_hdlr, &ov08d10_ctrl_ops,
				       V4L2_CID_LINK_FREQ,
				       link_freq_size - 1,
				       0,
				       ov08d10->priv_lane->link_freq_menu);
	if (ov08d10->link_freq)
		ov08d10->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	pixel_rate_max = to_rate(ov08d10->priv_lane->link_freq_menu, 0,
				 ov08d10->cur_mode->data_lanes);
	ov08d10->pixel_rate =
		v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
				  V4L2_CID_PIXEL_RATE, 0, pixel_rate_max, 1,
				  pixel_rate_max);

	mode = ov08d10->cur_mode;
	vblank_def = mode->vts_def - mode->height;
	vblank_min = mode->vts_min - mode->height;
	ov08d10->vblank =
		v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
				  V4L2_CID_VBLANK, vblank_min,
				  ov08d10_vblank_max(mode), mode->vblank_step ?: 1,
				  vblank_def);

	h_blank = to_pixels_per_line(ov08d10->priv_lane->link_freq_menu,
				     mode->hts, mode->link_freq_index,
				     mode->data_lanes) -
				     mode->width;
	ov08d10->hblank = v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
					    V4L2_CID_HBLANK, h_blank, h_blank,
					    1, h_blank);
	if (ov08d10->hblank)
		ov08d10->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

#ifdef OV08D10_UKE
	/* Report gain values that can be represented by the sensor registers. */
	if (ov08d10->uke_power) {
		again_step = BIT(OV08D10_ANAL_GAIN_SHIFT);
		dgain_step = BIT(OV08D10_DGTL_GAIN_SHIFT);
		dgain_max = round_down(dgain_max, dgain_step);
	}
#endif
	v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  OV08D10_ANAL_GAIN_MIN, OV08D10_ANAL_GAIN_MAX,
			  again_step, OV08D10_ANAL_GAIN_MIN);

	v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  OV08D10_DGTL_GAIN_MIN, dgain_max,
			  dgain_step, OV08D10_DGTL_GAIN_DEFAULT);

	exposure_max = ov08d10_exposure_max(mode, vblank_def);
	ov08d10->exposure = v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
					      V4L2_CID_EXPOSURE,
					      OV08D10_EXPOSURE_MIN,
					      exposure_max,
					      OV08D10_EXPOSURE_STEP,
					      exposure_max);

	v4l2_ctrl_new_std_menu_items(ctrl_hdlr, &ov08d10_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(ov08d10_test_pattern_menu) - 1,
				     0, 0, ov08d10_test_pattern_menu);

	ov08d10->hflip = v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
					   V4L2_CID_HFLIP, 0, 1, 1, 0);
	if (ov08d10->hflip)
		ov08d10->hflip->flags |= V4L2_CTRL_FLAG_MODIFY_LAYOUT;
	ov08d10->vflip = v4l2_ctrl_new_std(ctrl_hdlr, &ov08d10_ctrl_ops,
					   V4L2_CID_VFLIP, 0, 1, 1, 0);
	if (ov08d10->vflip)
		ov08d10->vflip->flags |= V4L2_CTRL_FLAG_MODIFY_LAYOUT;

	if (ctrl_hdlr->error)
		return ctrl_hdlr->error;

#ifdef OV08D10_UKE
	if (ov08d10->uke_power) {
		struct v4l2_fwnode_device_properties props;
		struct v4l2_ctrl *frequency;
		int maximum = V4L2_CID_POWER_LINE_FREQUENCY_60HZ;

#ifdef OV08D10_UKE_FLICKER
		if (ov08d10->flicker)
			maximum = V4L2_CID_POWER_LINE_FREQUENCY_AUTO;
#endif
		frequency = v4l2_ctrl_new_std_menu(ctrl_hdlr, &ov08d10_ctrl_ops,
						   V4L2_CID_POWER_LINE_FREQUENCY,
						   maximum, 0,
						   V4L2_CID_POWER_LINE_FREQUENCY_DISABLED);
		if (ctrl_hdlr->error)
			return ctrl_hdlr->error;

		if (!mode->exposure_scale)
			frequency->flags |= V4L2_CTRL_FLAG_INACTIVE;
		ov08d10->exposure_cluster[0] = ov08d10->exposure;
		ov08d10->exposure_cluster[1] = frequency;
		v4l2_ctrl_cluster(ARRAY_SIZE(ov08d10->exposure_cluster),
				  ov08d10->exposure_cluster);

		ret = v4l2_fwnode_device_parse(ov08d10->dev, &props);
		if (ret)
			return ret;

		ret = v4l2_ctrl_new_fwnode_properties(ctrl_hdlr, NULL, &props);
		if (ret)
			return ret;
	}
#endif
	ov08d10->sd.ctrl_handler = ctrl_hdlr;

	return 0;
}

static void ov08d10_update_pad_format(struct ov08d10 *ov08d10,
				      const struct ov08d10_mode *mode,
				      struct v4l2_mbus_framefmt *fmt)
{
	fmt->width = mode->width;
	fmt->height = mode->height;
	fmt->code = ov08d10_get_format_code(ov08d10);
	fmt->field = V4L2_FIELD_NONE;
}

static int ov08d10_start_streaming(struct ov08d10 *ov08d10)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	const struct ov08d10_reg_list *reg_list;
	int link_freq_index, ret;

	link_freq_index = ov08d10->cur_mode->link_freq_index;
	reg_list =
		&ov08d10->priv_lane->link_freq_configs[link_freq_index]
			 .reg_list[ov08d10->xvclk_index];

	/* soft reset */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x00);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to reset sensor\n");
		return ret;
	}
	ret = i2c_smbus_write_byte_data(client, 0x20, 0x0e);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to reset sensor\n");
		return ret;
	}
	usleep_range(3000, 4000);
	ret = i2c_smbus_write_byte_data(client, 0x20, 0x0b);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to reset sensor\n");
		return ret;
	}

	/* update sensor setting */
	ret = ov08d10_write_reg_list(ov08d10, reg_list);
	if (ret) {
		dev_err(ov08d10->dev, "failed to set plls\n");
		return ret;
	}

	reg_list = &ov08d10->cur_mode->reg_list;
	ret = ov08d10_write_reg_list(ov08d10, reg_list);
	if (!ret && ov08d10->cur_mode->window_regs.num_of_regs) {
		ret = ov08d10_write_reg_list(ov08d10, &ov08d10->cur_mode->window_regs);
		if (!ret)
			ret = ov08d10_write_reg_list(ov08d10, &lane_2_mode_3264_suffix);
	}
	if (ret) {
		dev_err(ov08d10->dev, "failed to set mode\n");
		return ret;
	}

	ret = __v4l2_ctrl_handler_setup(ov08d10->sd.ctrl_handler);
	if (ret)
		return ret;

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x00);
	if (ret < 0)
		return ret;

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_MODE_SELECT,
					OV08D10_MODE_STREAMING);
	if (ret < 0)
		return ret;

	return i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
}

static int ov08d10_stop_streaming(struct ov08d10 *ov08d10)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	int ret;

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x00);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to stop streaming\n");
		return ret;
	}
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_MODE_SELECT,
					OV08D10_MODE_STANDBY);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to stop streaming\n");
		return ret;
	}

	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x01);
	if (ret < 0)
		dev_err(ov08d10->dev, "failed to stop streaming\n");
	return ret;
}

static int ov08d10_put_stream_power(struct ov08d10 *ov08d10, int ret)
{
#ifdef OV08D10_UKE
	if (ov08d10->uke_power) {
		int cleanup = pm_runtime_put_sync_suspend(ov08d10->dev);

		return cleanup < 0 ? cleanup : ret;
	}
#endif
	pm_runtime_put(ov08d10->dev);
	return ret;
}

static int ov08d10_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);
	int ret = 0;

	mutex_lock(&ov08d10->mutex);
#ifdef OV08D10_UKE
	if (ov08d10->uke_power && ov08d10->uke_streaming == !!enable) {
		mutex_unlock(&ov08d10->mutex);
		return 0;
	}
#endif
	if (enable) {
		ret = pm_runtime_resume_and_get(ov08d10->dev);
		if (ret < 0) {
			mutex_unlock(&ov08d10->mutex);
			return ret;
		}

		ret = ov08d10_start_streaming(ov08d10);
#ifdef OV08D10_UKE_FLICKER
		if (!ret && ov08d10->flicker && ov08d10->cur_mode->exposure_scale)
			ret = ov08d10->flicker->ops->set_stream(ov08d10->flicker->controller,
							    UKE_FLICKER_FRONT, true);
#endif
		if (ret) {
			enable = 0;
			ov08d10_stop_streaming(ov08d10);
			ret = ov08d10_put_stream_power(ov08d10, ret);
		}
	} else {
#ifdef OV08D10_UKE_FLICKER
		if (ov08d10->flicker) {
			ov08d10->flicker->ops->set_stream(ov08d10->flicker->controller,
						      UKE_FLICKER_FRONT, false);
			ov08d10->flicker_hz = 0;
		}
#endif
		ret = ov08d10_stop_streaming(ov08d10);
#ifdef OV08D10_UKE
		if (!ov08d10->uke_power)
#endif
			ret = 0;
		ret = ov08d10_put_stream_power(ov08d10, ret);
	}

#ifdef OV08D10_UKE
	if (ov08d10->uke_power)
		ov08d10->uke_streaming = !!enable;
#endif
	/* vflip and hflip cannot change during streaming */
	__v4l2_ctrl_grab(ov08d10->vflip, enable);
	__v4l2_ctrl_grab(ov08d10->hflip, enable);

	mutex_unlock(&ov08d10->mutex);

	return ret;
}

static int ov08d10_set_format(struct v4l2_subdev *sd,
			      const struct v4l2_subdev_client_info *ci,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_format *fmt)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);
	const struct ov08d10_mode *mode;
	s32 vblank_def, h_blank;
	s64 pixel_rate;

	mode = v4l2_find_nearest_size(ov08d10->priv_lane->sp_modes,
				      ov08d10->modes_size,
				      width, height, fmt->format.width,
				      fmt->format.height);
	mode = ov08d10_resolve_mode(ov08d10, mode);

	mutex_lock(&ov08d10->mutex);
#ifdef OV08D10_UKE
	if (ov08d10->uke_streaming && fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE) {
		if (mode != ov08d10->cur_mode) {
			mutex_unlock(&ov08d10->mutex);
			return -EBUSY;
		}
		ov08d10_update_pad_format(ov08d10, mode, &fmt->format);
		mutex_unlock(&ov08d10->mutex);
		return 0;
	}
#endif
	ov08d10_update_pad_format(ov08d10, mode, &fmt->format);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		*v4l2_subdev_state_get_format(sd_state, fmt->pad) =
								fmt->format;
		*v4l2_subdev_state_get_crop(sd_state, fmt->pad) = mode->crop;
	} else {
		const struct ov08d10_mode *old_mode = ov08d10->cur_mode;

		ov08d10->cur_mode = mode;
#ifdef OV08D10_UKE
		if (ov08d10->exposure_cluster[1])
			v4l2_ctrl_activate(ov08d10->exposure_cluster[1],
					   !!mode->exposure_scale);
#endif
		__v4l2_ctrl_s_ctrl(ov08d10->link_freq, mode->link_freq_index);
		pixel_rate = to_rate(ov08d10->priv_lane->link_freq_menu,
				     mode->link_freq_index,
				     ov08d10->cur_mode->data_lanes);
		__v4l2_ctrl_s_ctrl_int64(ov08d10->pixel_rate, pixel_rate);

		/* Update limits and set FPS to default */
		vblank_def = mode->vts_def - mode->height;
		__v4l2_ctrl_modify_range(ov08d10->vblank,
					 mode->vts_min - mode->height,
					 ov08d10_vblank_max(mode), mode->vblank_step ?: 1,
					 vblank_def);
		__v4l2_ctrl_s_ctrl(ov08d10->vblank, vblank_def);
		/* Equal VBLANK values can suppress the control callback. */
		if (mode != old_mode &&
		    (mode->legacy_exposure_vts || old_mode->legacy_exposure_vts ||
		     mode->exposure_margin != old_mode->exposure_margin))
			ov08d10_update_exposure_range(ov08d10, vblank_def);
		h_blank = to_pixels_per_line(ov08d10->priv_lane->link_freq_menu,
					     mode->hts,
					     mode->link_freq_index,
					     ov08d10->cur_mode->data_lanes)
					     - mode->width;
		__v4l2_ctrl_modify_range(ov08d10->hblank, h_blank, h_blank, 1,
					 h_blank);
	}

	mutex_unlock(&ov08d10->mutex);

	return 0;
}

static int ov08d10_get_format(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_format *fmt)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

	mutex_lock(&ov08d10->mutex);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		fmt->format = *v4l2_subdev_state_get_format(sd_state,
							    fmt->pad);
	else
		ov08d10_update_pad_format(ov08d10, ov08d10->cur_mode,
					  &fmt->format);

	mutex_unlock(&ov08d10->mutex);

	return 0;
}

static int ov08d10_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

	if (code->index > 0)
		return -EINVAL;

	mutex_lock(&ov08d10->mutex);
	code->code = ov08d10_get_format_code(ov08d10);
	mutex_unlock(&ov08d10->mutex);

	return 0;
}

static int ov08d10_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *sd_state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

	if (fse->index >= ov08d10->modes_size)
		return -EINVAL;

	mutex_lock(&ov08d10->mutex);
	if (fse->code != ov08d10_get_format_code(ov08d10)) {
		mutex_unlock(&ov08d10->mutex);
		return -EINVAL;
	}
	mutex_unlock(&ov08d10->mutex);

	fse->min_width = ov08d10->priv_lane->sp_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = ov08d10->priv_lane->sp_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static int ov08d10_get_selection(struct v4l2_subdev *sd,
				const struct v4l2_subdev_client_info *ci,
				struct v4l2_subdev_state *sd_state,
				struct v4l2_subdev_selection *sel)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

	if (sel->pad || (sel->which != V4L2_SUBDEV_FORMAT_TRY &&
			sel->which != V4L2_SUBDEV_FORMAT_ACTIVE))
		return -EINVAL;

	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
		mutex_lock(&ov08d10->mutex);
		if (sel->which == V4L2_SUBDEV_FORMAT_TRY)
			sel->r = *v4l2_subdev_state_get_crop(sd_state, sel->pad);
		else
			sel->r = ov08d10->cur_mode->crop;
		mutex_unlock(&ov08d10->mutex);
		return 0;
	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r = (struct v4l2_rect) {
			.width = OV08D10_NATIVE_WIDTH,
			.height = OV08D10_NATIVE_HEIGHT,
		};
		return 0;
	case V4L2_SEL_TGT_CROP_DEFAULT:
#ifdef OV08D10_UKE
		if (ov08d10->uke_power) {
			sel->r = ov08d10_uke_full_mode.crop;
			return 0;
		}
#endif
		fallthrough;
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r = (struct v4l2_rect) {
			.left = OV08D10_PIXEL_ARRAY_LEFT,
			.top = OV08D10_PIXEL_ARRAY_TOP,
			.width = OV08D10_PIXEL_ARRAY_WIDTH,
			.height = OV08D10_PIXEL_ARRAY_HEIGHT,
		};
		return 0;
	default:
		return -EINVAL;
	}
}

static int ov08d10_open(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

	mutex_lock(&ov08d10->mutex);
	ov08d10_update_pad_format(ov08d10, &ov08d10->priv_lane->sp_modes[0],
				  v4l2_subdev_state_get_format(fh->state, 0));
	*v4l2_subdev_state_get_crop(fh->state, 0) =
		ov08d10->priv_lane->sp_modes[0].crop;
	mutex_unlock(&ov08d10->mutex);

	return 0;
}

static const struct v4l2_subdev_video_ops ov08d10_video_ops = {
	.s_stream = ov08d10_set_stream,
};

static int ov08d10_enum_frame_interval(struct v4l2_subdev *sd,
				      struct v4l2_subdev_state *state,
				      struct v4l2_subdev_frame_interval_enum *fie)
{
	struct ov08d10 *sensor = to_ov08d10(sd);
	const s64 *freqs = sensor->priv_lane->link_freq_menu;
	unsigned int i;

	if (fie->pad || fie->stream || fie->index > 1)
		return -EINVAL;

	mutex_lock(&sensor->mutex);
	if (fie->code != ov08d10_get_format_code(sensor)) {
		mutex_unlock(&sensor->mutex);
		return -EINVAL;
	}
	mutex_unlock(&sensor->mutex);

	for (i = 0; i < sensor->modes_size; i++) {
		const struct ov08d10_mode *mode = &sensor->priv_lane->sp_modes[i];
		u32 rate, line_length;

		if (mode->width != fie->width || mode->height != fie->height)
			continue;

		mode = ov08d10_resolve_mode(sensor, mode);
		/* Keep the default first. Only advertise a distinct fast endpoint. */
		if (fie->index && mode->vts_min == mode->vts_def)
			return -EINVAL;
		rate = to_rate(freqs, mode->link_freq_index, mode->data_lanes);
		line_length = to_pixels_per_line(freqs, mode->hts,
						mode->link_freq_index, mode->data_lanes);
		ov_camera_interval(&fie->interval, rate, line_length,
				   fie->index ? mode->vts_min : mode->vts_def);
		return 0;
	}

	return -EINVAL;
}

static int ov08d10_get_frame_interval(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state,
				     struct v4l2_subdev_frame_interval *fi)
{
	struct ov08d10 *sensor = to_ov08d10(sd);
	int ret;

	mutex_lock(&sensor->mutex);
	ret = ov_camera_active_interval(fi, sensor->cur_mode->width,
					sensor->cur_mode->height, sensor->pixel_rate,
					sensor->hblank, sensor->vblank, false);
	mutex_unlock(&sensor->mutex);

	return ret;
}

static int ov08d10_set_frame_interval(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state,
				     struct v4l2_subdev_frame_interval *fi)
{
	struct ov08d10 *sensor = to_ov08d10(sd);
	int ret;

	mutex_lock(&sensor->mutex);
	ret = ov_camera_active_interval(fi, sensor->cur_mode->width,
					sensor->cur_mode->height, sensor->pixel_rate,
					sensor->hblank, sensor->vblank, true);
	mutex_unlock(&sensor->mutex);

	return ret;
}

static const struct v4l2_subdev_pad_ops ov08d10_pad_ops = {
	.set_fmt = ov08d10_set_format,
	.get_fmt = ov08d10_get_format,
	.enum_mbus_code = ov08d10_enum_mbus_code,
	.enum_frame_size = ov08d10_enum_frame_size,
	.enum_frame_interval = ov08d10_enum_frame_interval,
	.get_frame_interval = ov08d10_get_frame_interval,
	.set_frame_interval = ov08d10_set_frame_interval,
	.get_selection = ov08d10_get_selection,
};

#ifdef OV08D10_UKE
static const struct v4l2_subdev_core_ops ov08d10_core_ops = {
	.subscribe_event = v4l2_ctrl_subdev_subscribe_event,
	.unsubscribe_event = v4l2_event_subdev_unsubscribe,
};
#endif

static const struct v4l2_subdev_ops ov08d10_subdev_ops = {
#ifdef OV08D10_UKE
	.core = &ov08d10_core_ops,
#endif
	.video = &ov08d10_video_ops,
	.pad = &ov08d10_pad_ops,
};

static const struct v4l2_subdev_internal_ops ov08d10_internal_ops = {
	.open = ov08d10_open,
};

static int ov08d10_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

#ifdef OV08D10_UKE
	if (ov08d10->uke_power)
		return uke_front_sensor_off(ov08d10->uke_power);
#endif
	reset_control_assert(ov08d10->reset);

	regulator_bulk_disable(ARRAY_SIZE(ov08d10->supplies),
			       ov08d10->supplies);

	clk_disable_unprepare(ov08d10->clk);

	return 0;
}

static int ov08d10_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov08d10 *ov08d10 = to_ov08d10(sd);
	int ret;

#ifdef OV08D10_UKE
	if (ov08d10->uke_power) {
		u16 id;
		int cleanup;

		ret = uke_front_sensor_on(ov08d10->uke_power);
		if (ret)
			return ret;
		ret = uke_front_sensor_paged_id(to_i2c_client(dev), &id);
		if (!ret && id != OV08D10_CHIP_ID)
			ret = -ENODEV;
		if (!ret)
			return 0;
		cleanup = uke_front_sensor_off(ov08d10->uke_power);
		return cleanup ?: ret;
	}
#endif
	ret = regulator_bulk_enable(ARRAY_SIZE(ov08d10->supplies),
				    ov08d10->supplies);
	if (ret < 0) {
		dev_err(dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	ret = clk_prepare_enable(ov08d10->clk);
	if (ret < 0) {
		dev_err(dev, "failed to enable imaging clock: %d\n", ret);
		goto disable_supplies;
	}

	if (ov08d10->reset) {
		/* Delay from DVDD stable to sensor XSHUTDN pull up: 5ms */
		fsleep(5 * USEC_PER_MSEC);

		ret = reset_control_deassert(ov08d10->reset);
		if (ret) {
			dev_err(dev, "failed to release sensor reset: %d\n", ret);
			clk_disable_unprepare(ov08d10->clk);
			goto disable_supplies;
		}

		/* Delay from XSHUTDN pull up to SCCB start: 8ms */
		fsleep(8 * USEC_PER_MSEC);
	}

	return 0;

disable_supplies:
	regulator_bulk_disable(ARRAY_SIZE(ov08d10->supplies),
			       ov08d10->supplies);
	return ret;
}

static int ov08d10_identify_module(struct ov08d10 *ov08d10)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov08d10->sd);
	u32 val;
	u16 chip_id;
	int ret;

	/* System control registers */
	ret = i2c_smbus_write_byte_data(client, OV08D10_REG_PAGE, 0x00);
	if (ret < 0)
		return ret;

	/* Validate the chip ID */
	ret = i2c_smbus_read_byte_data(client, OV08D10_REG_CHIP_ID_0);
	if (ret < 0)
		return ret;

	val = ret << 8;

	ret = i2c_smbus_read_byte_data(client, OV08D10_REG_CHIP_ID_1);
	if (ret < 0)
		return ret;

	chip_id = val | ret;

	if ((chip_id & OV08D10_ID_MASK) != OV08D10_CHIP_ID) {
		dev_err(ov08d10->dev, "unexpected sensor id(0x%04x)\n",
			chip_id);
		return -EINVAL;
	}

	return 0;
}

static int ov08d10_get_hwcfg(struct ov08d10 *ov08d10)
{
	struct device *dev = ov08d10->dev;
	struct fwnode_handle *ep;
	struct fwnode_handle *fwnode = dev_fwnode(dev);
	struct v4l2_fwnode_endpoint bus_cfg = {
		.bus_type = V4L2_MBUS_CSI2_DPHY
	};
	unsigned int i, j;
	int ret;

	if (!fwnode)
		return -ENXIO;

	ep = fwnode_graph_get_next_endpoint(fwnode, NULL);
	if (!ep)
		return -ENXIO;

	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &bus_cfg);
	fwnode_handle_put(ep);
	if (ret)
		return ret;

	/* Get number of data lanes */
	if (bus_cfg.bus.mipi_csi2.num_data_lanes != 2) {
		dev_err(dev, "number of CSI2 data lanes %d is not supported\n",
			bus_cfg.bus.mipi_csi2.num_data_lanes);
		ret = -EINVAL;
		goto check_hwcfg_error;
	}

	dev_dbg(dev, "Using %u data lanes\n",
		bus_cfg.bus.mipi_csi2.num_data_lanes);

	ov08d10->priv_lane = &lane_cfg_2;
	ov08d10->modes_size = ov08d10_modes_num(ov08d10) - 1;

#ifdef OV08D10_UKE
	if (ov08d10->uke_power)
		ov08d10->modes_size++;

	if (ov08d10->uke_power &&
	    (bus_cfg.bus.mipi_csi2.data_lanes[0] != 0 ||
	     bus_cfg.bus.mipi_csi2.data_lanes[1] != 1 ||
	     bus_cfg.nr_of_link_frequencies != ARRAY_SIZE(lane_cfg_2.link_freq_menu))) {
		ret = -EINVAL;
		goto check_hwcfg_error;
	}
#endif
	if (!bus_cfg.nr_of_link_frequencies) {
		dev_err(dev, "no link frequencies defined\n");
		ret = -EINVAL;
		goto check_hwcfg_error;
	}

	for (i = 0; i < ARRAY_SIZE(ov08d10->priv_lane->link_freq_menu); i++) {
		for (j = 0; j < bus_cfg.nr_of_link_frequencies; j++) {
			if (ov08d10->priv_lane->link_freq_menu[i] ==
			    bus_cfg.link_frequencies[j])
				break;
		}

		if (j == bus_cfg.nr_of_link_frequencies) {
			dev_err(dev, "no link frequency %lld supported\n",
				ov08d10->priv_lane->link_freq_menu[i]);
			ret = -EINVAL;
			goto check_hwcfg_error;
		}
	}

check_hwcfg_error:
	v4l2_fwnode_endpoint_free(&bus_cfg);

	return ret;
}

static void ov08d10_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov08d10 *ov08d10 = to_ov08d10(sd);

#ifdef OV08D10_UKE
	if (ov08d10->uke_power && !sd->ctrl_handler)
		return;
#endif
	v4l2_async_unregister_subdev(sd);
#ifdef OV08D10_UKE_FLICKER
	ov08d10_flicker_detach(ov08d10);
#endif
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(sd->ctrl_handler);
	pm_runtime_disable(ov08d10->dev);
	if (!pm_runtime_status_suspended(ov08d10->dev)) {
		ov08d10_power_off(ov08d10->dev);
		pm_runtime_set_suspended(ov08d10->dev);
	}
	mutex_destroy(&ov08d10->mutex);
}

static int ov08d10_get_pm_resources(struct ov08d10 *ov08d10)
{
	unsigned long freq;
	unsigned int i;
	int ret;

	ov08d10->clk = devm_v4l2_sensor_clk_get(ov08d10->dev, NULL);
	if (IS_ERR(ov08d10->clk))
		return dev_err_probe(ov08d10->dev, PTR_ERR(ov08d10->clk),
				     "failed to get clock\n");

	freq = clk_get_rate(ov08d10->clk);
	for (i = 0; i < ARRAY_SIZE(ov08d10_xvclk_freqs); i++) {
		if (freq == ov08d10_xvclk_freqs[i])
			break;
	}
	if (i >= ARRAY_SIZE(ov08d10_xvclk_freqs))
		return dev_err_probe(ov08d10->dev, -EINVAL,
				     "external clock rate %lu is not supported\n",
				     freq);
	ov08d10->xvclk_index = i;

	ov08d10->reset = devm_reset_control_get_optional_exclusive(ov08d10->dev, NULL);
	if (IS_ERR(ov08d10->reset))
		return dev_err_probe(ov08d10->dev, PTR_ERR(ov08d10->reset),
				     "failed to get reset\n");
	reset_control_assert(ov08d10->reset);

	for (i = 0; i < ARRAY_SIZE(ov08d10_supply_names); i++)
		ov08d10->supplies[i].supply = ov08d10_supply_names[i];

	ret = devm_regulator_bulk_get(ov08d10->dev,
				      ARRAY_SIZE(ov08d10->supplies),
				      ov08d10->supplies);
	if (ret)
		return dev_err_probe(ov08d10->dev, ret,
				     "failed to get regulators\n");

	return 0;
}

static int ov08d10_probe(struct i2c_client *client)
{
	struct ov08d10 *ov08d10;
	bool powered = false;
	int ret;

	ov08d10 = devm_kzalloc(&client->dev, sizeof(*ov08d10), GFP_KERNEL);
	if (!ov08d10)
		return -ENOMEM;
	ov08d10->dev = &client->dev;

#ifdef OV08D10_UKE
	if (of_device_is_compatible(client->dev.of_node, "xiaomi,uke-ov08d10")) {
		ret = uke_front_camera_check_bus(client);
		if (ret)
			return ret;
		ret = uke_front_sensor_pins_graph(ov08d10->dev);
		if (ret)
			return ret;
		ov08d10->uke_power = devm_kzalloc(ov08d10->dev,
					       sizeof(*ov08d10->uke_power), GFP_KERNEL);
		if (!ov08d10->uke_power)
			return -ENOMEM;
		ov08d10->uke_power->sensor = ov08d10->dev;
	}
#endif

	ret = ov08d10_get_hwcfg(ov08d10);
	if (ret)
		return dev_err_probe(ov08d10->dev, ret, "failed to get HW configuration\n");

	v4l2_i2c_subdev_init(&ov08d10->sd, client, &ov08d10_subdev_ops);

#ifdef OV08D10_UKE
	if (ov08d10->uke_power) {
		ret = uke_front_camera_get_resources(ov08d10->uke_power);
		if (ret)
			return dev_err_probe(ov08d10->dev, ret, "front camera resources\n");
		ov08d10->xvclk_index = ARRAY_SIZE(ov08d10_xvclk_freqs);
		for (unsigned int i = 0; i < ARRAY_SIZE(ov08d10_xvclk_freqs); i++) {
			if (ov08d10_xvclk_freqs[i] == UKE_CAMERA_MCLK_HZ) {
				ov08d10->xvclk_index = i;
				break;
			}
		}
		if (ov08d10->xvclk_index >= ARRAY_SIZE(ov08d10_xvclk_freqs))
			return -EINVAL;
		ret = ov08d10_power_on(ov08d10->dev);
		if (!ret)
			ret = ov08d10_power_off(ov08d10->dev);
		if (ov08d10->uke_power->fault) {
			dev_err(ov08d10->dev, "front camera power fault %d\n", ov08d10->uke_power->fault);
			return 0;
		}
		if (ret)
			return dev_err_probe(ov08d10->dev, ret, "fitted front camera identity\n");
		/* Match the sensor model used by camera userspace. */
		v4l2_i2c_subdev_set_name(&ov08d10->sd, client, "ov08d10", NULL);
	} else
#endif
	{
		ret = ov08d10_get_pm_resources(ov08d10);
		if (ret)
			return ret;
		ret = ov08d10_power_on(ov08d10->dev);
		if (ret)
			return dev_err_probe(ov08d10->dev, ret, "failed to power on\n");
		powered = true;

		ret = ov08d10_identify_module(ov08d10);
		if (ret) {
			dev_err(ov08d10->dev, "failed to find sensor: %d\n", ret);
			goto probe_error_power_off;
		}
	}

	mutex_init(&ov08d10->mutex);
#ifdef OV08D10_UKE_FLICKER
	if (ov08d10->uke_power) {
		ret = ov08d10_flicker_attach(ov08d10);
		if (ret) {
			mutex_destroy(&ov08d10->mutex);
			return dev_err_probe(ov08d10->dev, ret, "front camera flicker controller\n");
		}
	}
#endif
	ov08d10->cur_mode = ov08d10_resolve_mode(ov08d10,
					      &ov08d10->priv_lane->sp_modes[0]);
	ret = ov08d10_init_controls(ov08d10);
	if (ret) {
		dev_err(ov08d10->dev, "failed to init controls: %d\n", ret);
		goto probe_error_v4l2_ctrl_handler_free;
	}

	ov08d10->sd.internal_ops = &ov08d10_internal_ops;
	ov08d10->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
#ifdef OV08D10_UKE
	ov08d10->sd.flags |= V4L2_SUBDEV_FL_HAS_EVENTS;
#endif
	ov08d10->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	ov08d10->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&ov08d10->sd.entity, 1, &ov08d10->pad);
	if (ret) {
		dev_err(ov08d10->dev, "failed to init entity pads: %d\n", ret);
		goto probe_error_v4l2_ctrl_handler_free;
	}

	if (powered)
		pm_runtime_set_active(ov08d10->dev);
	pm_runtime_enable(ov08d10->dev);

	ret = v4l2_async_register_subdev_sensor(&ov08d10->sd);
	if (ret < 0) {
		dev_err(ov08d10->dev, "failed to register V4L2 subdev: %d\n",
			ret);
		goto probe_error_media_entity_cleanup;
	}

	pm_runtime_idle(ov08d10->dev);

	return 0;

probe_error_media_entity_cleanup:
	pm_runtime_disable(ov08d10->dev);
	pm_runtime_set_suspended(ov08d10->dev);
	media_entity_cleanup(&ov08d10->sd.entity);

probe_error_v4l2_ctrl_handler_free:
#ifdef OV08D10_UKE_FLICKER
	ov08d10_flicker_detach(ov08d10);
#endif
	v4l2_ctrl_handler_free(ov08d10->sd.ctrl_handler);
	mutex_destroy(&ov08d10->mutex);

probe_error_power_off:
	if (powered)
		ov08d10_power_off(ov08d10->dev);

	return ret;
}

static DEFINE_RUNTIME_DEV_PM_OPS(ov08d10_pm_ops,
				 ov08d10_power_off, ov08d10_power_on, NULL);

#ifdef CONFIG_ACPI
static const struct acpi_device_id ov08d10_acpi_ids[] = {
	{ "OVTI08D1" },
	{ /* sentinel */ }
};

MODULE_DEVICE_TABLE(acpi, ov08d10_acpi_ids);
#endif

static const struct of_device_id ov08d10_of_match[] = {
	{ .compatible = "ovti,ov08d10" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ov08d10_of_match);

static struct i2c_driver ov08d10_i2c_driver = {
	.driver = {
		.name = "ov08d10",
		.pm = pm_ptr(&ov08d10_pm_ops),
		.acpi_match_table = ACPI_PTR(ov08d10_acpi_ids),
		.of_match_table = ov08d10_of_match,
	},
	.probe = ov08d10_probe,
	.remove = ov08d10_remove,
};

module_i2c_driver(ov08d10_i2c_driver);

#ifdef OV08D10_UKE
static int __maybe_unused ov08d10_uke_system_suspend(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov08d10 *ov08d10 = to_ov08d10(sd);
	int ret;

	if (!sd->ctrl_handler)
		return READ_ONCE(ov08d10->uke_power->fault);
	mutex_lock(&ov08d10->mutex);
	ret = ov08d10->uke_power->fault;
	if (!ret)
		ret = ov08d10->uke_streaming ? -EBUSY : pm_runtime_force_suspend(dev);
	mutex_unlock(&ov08d10->mutex);
	return ret;
}

static void ov08d10_uke_shutdown(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	int ret;

	if (!sd->ctrl_handler)
		return;
	ret = ov08d10_set_stream(sd, 0);
	if (ret)
		dev_err(&client->dev, "front camera shutdown: %d\n", ret);
}

static const struct dev_pm_ops ov08d10_uke_pm_ops = {
	SET_RUNTIME_PM_OPS(ov08d10_power_off, ov08d10_power_on, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(ov08d10_uke_system_suspend, pm_runtime_force_resume)
};

static const struct of_device_id ov08d10_uke_of_match[] = {
	{ .compatible = "xiaomi,uke-ov08d10" },
	{ }
};

static struct i2c_driver ov08d10_uke_driver = {
	.driver = {
		.name = "uke-ov08d10",
		.of_match_table = ov08d10_uke_of_match,
		.pm = pm_ptr(&ov08d10_uke_pm_ops),
		.suppress_bind_attrs = true,
	},
	.probe = ov08d10_probe,
	.remove = ov08d10_remove,
	.shutdown = ov08d10_uke_shutdown,
};
builtin_i2c_driver(ov08d10_uke_driver);
#endif

MODULE_AUTHOR("Su, Jimmy <jimmy.su@intel.com>");
MODULE_DESCRIPTION("OmniVision ov08d10 sensor driver");
MODULE_LICENSE("GPL v2");
