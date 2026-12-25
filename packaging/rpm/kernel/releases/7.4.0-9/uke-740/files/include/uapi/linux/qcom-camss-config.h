/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
/*
 * Qualcomm CAMSS ISP Driver - Userspace API
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _UAPI_LINUX_QCOM_CAMSS_CONFIG_H
#define _UAPI_LINUX_QCOM_CAMSS_CONFIG_H

#include <linux/types.h>
#include <linux/media/v4l2-isp.h>

/**
 * enum camss_params_block_type - CAMSS ISP parameter block identifiers
 *
 * Each value identifies one ISP processing block.  The value is placed in
 * the @type field of &struct v4l2_isp_params_block_header.
 *
 * @CAMSS_PARAMS_WB_GAIN: white balance gains and offsets (CLC_WB),
 *	&struct camss_params_wb_gain
 * @CAMSS_PARAMS_CHROMA_ENHAN: RGB to YUV colour transfer matrix
 *	(CLC_CHROMA_ENHAN), &struct camss_params_chroma_enhan
 * @CAMSS_PARAMS_COLOR_CORRECT: colour correction matrix (CLC_CC),
 *	&struct camss_params_color_correct
 * @CAMSS_PARAMS_GAMMA: per-channel gamma correction curves (CLC_GLUT),
 *	&struct camss_params_gamma
 * @CAMSS_PARAMS_AEC_BHIST: region of the AEC Bayer histogram statistics,
 *	&struct camss_params_aec_bhist
 * @CAMSS_PARAMS_IFE_DEMOSAIC: edge adjustments for fitted IFE860 demosaic,
 *	&struct camss_params_ife_demosaic
 * @CAMSS_PARAMS_IFE_BLACK_LEVEL: manual IFE860 black-level subtraction,
 *	&struct camss_params_ife_black_level
 * @CAMSS_PARAMS_IFE_CROP_POSITION: relocate the active IFE860 output crop,
 *	&struct camss_params_ife_crop_position
 */
enum camss_params_block_type {
	CAMSS_PARAMS_WB_GAIN = 1,
	CAMSS_PARAMS_CHROMA_ENHAN = 2,
	CAMSS_PARAMS_COLOR_CORRECT = 3,
	CAMSS_PARAMS_GAMMA = 4,
	CAMSS_PARAMS_AEC_BHIST = 5,
	CAMSS_PARAMS_IFE_DEMOSAIC = 6,
	CAMSS_PARAMS_IFE_BLACK_LEVEL = 7,
	CAMSS_PARAMS_IFE_CROP_POSITION = 8,
};

/* Number of entries in each gamma channel LUT. */
#define CAMSS_GAMMA_LUT_SIZE	256

/*
 * Fitted IFE860 only. Combine with BLOCK_ENABLE to apply positive Q10
 * multipliers to the sensor's calibrated startup gains. Set all three
 * multipliers to 1024 to restore those gains. If the highest result
 * exceeds unity, reduce all three together to retain RAW10 headroom.
 * Use only one WB block in this buffer. Missing calibration or a gain
 * rounding to zero fails the entire buffer at application time.
 */
#define CAMSS_WB_GAIN_FL_FITTED (1U << V4L2_ISP_FL_DRIVER_FLAGS(0))

/**
 * struct camss_params_wb_gain - White Balance gains
 *
 * Implements the CLC_WB pipeline module.  The pipeline applies three
 * sequential operations per channel:
 *   1. Subtract sub-offset (black-level subtraction)
 *   2. Multiply by gain    (colour balance)
 *   3. Add add-offset      (output pedestal)
 *
 * Gains are 15uQ10 (15-bit unsigned, 10 fractional bits). Offsets
 * are 16-bit unsigned, normalised to full input scale (65535 = 1.0)
 *
 * @header:   block header; @header.type = CAMSS_PARAMS_WB_GAIN
 * @g_gain:   green channel gain (15uQ10, 1024 = 1.0)
 * @b_gain:   blue  channel gain (15uQ10, 1024 = 1.0)
 * @r_gain:   red   channel gain (15uQ10, 1024 = 1.0)
 * @g_sub:    green sub-offset, subtracted before gain (16u)
 * @b_sub:    blue  sub-offset, subtracted before gain (16u)
 * @r_sub:    red   sub-offset, subtracted before gain (16u)
 * @g_add:    green add-offset, added after gain (16u)
 * @b_add:    blue  add-offset, added after gain (16u)
 * @r_add:    red   add-offset, added after gain (16u)
 * @_pad:     padding for 64-bit alignment, must be zero
 */
struct camss_params_wb_gain {
	struct v4l2_isp_params_block_header header;
	__u16 g_gain;
	__u16 b_gain;
	__u16 r_gain;
	__u16 g_sub;
	__u16 b_sub;
	__u16 r_sub;
	__u16 g_add;
	__u16 b_add;
	__u16 r_add;
	__u16 _pad[3];
} __attribute__((aligned(8)));

/**
 * struct camss_params_chroma_enhan - RGB to YUV colour transfer matrix
 *
 * Implements the CLC_CHROMA_ENHAN pipeline module. All coefficients are
 * signed 12-bit fixed-point Q3.8 (range roughly -8.0 to +7.996).
 *
 * RGB2Y - Luma (Y) coefficients
 * Y = v0 * R + v1 * G + v2 * B
 *
 * @luma_v0:  R-to-Y coefficient (12sQ8)
 * @luma_v1:  G-to-Y coefficient (12sQ8)
 * @luma_v2:  B-to-Y coefficient (12sQ8)
 * @luma_k:   Y output offset    (9s,  0 = no offset)
 *
 * RGB2Cb - Chroma (Cb) coefficients
 * Cb = a x ((B - G) + b(R - G)) + KCb
 * with:
 *   a = ap, when (B-G) + b(R-G) > 0; a = am, when (B-G) + b(R-G) ≤ 0;
 *   b = bp when (R-G) > 0; b = bm when (R-G) ≤ 0
 *
 * @coeff_ap: Cb positive coefficient (12sQ8)
 * @coeff_am: Cb negative coefficient (12sQ8)
 * @coeff_bp: Cb positive coefficient (12sQ8)
 * @coeff_bm: Cb negative coefficient (12sQ8)
 * @kcb:      Cb output offset        (11s)
 *
 * RGB2Cr - Chroma (Cr) coefficients:
 * Cr = c x ((R - G) + d(B - G)) + KCr
 * with:
 *   c = cp, when (R-G) + d(B-G) > 0; c = cm, when (R-G) + d(B-G) ≤ 0
 *   d = dp when (B-G) > 0; d = dm when (B-G) ≤ 0
 *
 * @coeff_cp: Cr positive coefficient (12sQ8)
 * @coeff_cm: Cr negative coefficient (12sQ8)
 * @coeff_dp: Cr positive coefficient (12sQ8)
 * @coeff_dm: Cr negative coefficient (12sQ8)
 * @kcr:      Cr output offset        (11s)
 *
 * @header: generic block header; @header.type = CAMSS_PARAMS_CHROMA_ENHAN
 * @_pad:   padding for 64-bit alignment, must be zero
 */
struct camss_params_chroma_enhan {
	struct v4l2_isp_params_block_header header;
	__u16 luma_v0;
	__u16 luma_v1;
	__u16 luma_v2;
	__u16 luma_k;
	__u16 coeff_ap;
	__u16 coeff_am;
	__u16 coeff_bp;
	__u16 coeff_bm;
	__u16 coeff_cp;
	__u16 coeff_cm;
	__u16 coeff_dp;
	__u16 coeff_dm;
	__u16 kcb;
	__u16 kcr;
	__u16 _pad[2];
} __attribute__((aligned(8)));

/**
 * struct camss_params_color_correct - colour correction matrix
 *
 * Implements the CLC_CC pipeline module.  The matrix computes:
 *   Out_ch0 (G) = a0*G + b0*B + c0*R + k0
 *   Out_ch1 (B) = a1*G + b1*B + c1*R + k1
 *   Out_ch2 (R) = a2*G + b2*B + c2*R + k2
 *
 * @header:  block header; @header.type = CAMSS_PARAMS_COLOR_CORRECT
 * @a:       G-input coefficients per output channel (12s;
 *           a[0]=Out_G, a[1]=Out_B, a[2]=Out_R)
 * @b:       B-input coefficients (12s)
 * @c:       R-input coefficients (12s)
 * @k:       per-output-channel offsets (zero on the fitted IFE)
 * @qfactor: Q-format selector (2u):
 *           0 = 12sQ7  (range ~-16.0 .. +15.992)
 *           1 = 12sQ8  (range  ~-8.0 ..  +7.996)
 *           2 = 12sQ9  (range  ~-4.0 ..  +3.998)
 *           3 = 12sQ10 (range  ~-2.0 ..  +1.999)
 * @_pad:    padding for 64-bit alignment, must be zero
 */
struct camss_params_color_correct {
	struct v4l2_isp_params_block_header header;
	__u16 a[3];
	__u16 b[3];
	__u16 c[3];
	__u16 k[3];
	__u16 qfactor;
	__u16 _pad[3];
} __attribute__((aligned(8)));

/**
 * struct camss_params_gamma - per-channel gamma correction curves
 *
 * Implements the CLC_GLUT pipeline module, applied in the RGB domain.  It
 * holds one independent lookup table per colour channel. Each table is a
 * direct (not segmented) map of input level to output level.
 *
 * Each table has @CAMSS_GAMMA_LUT_SIZE (256) entries of 16-bit unsigned
 * output. The number of significant output bits follows the width of the
 * engine's internal bus; the upper bits are ignored by the hardware.
 *
 * The module maps a 12-bit input to an 8-bit output: the top 8 input bits
 * index the table and the low 4 bits are used to linearly interpolate
 * between adjacent entries. Entry i therefore represents the output for
 * input level i/255 of full scale.
 * Output range: 0x00 = black, 0xFF = white.
 *
 * How to fill a curve (same on all three channels for pure luminance
 * gamma; different curves per channel additionally shift colour balance):
 *
 *   Identity (pass-through, gamma 1.0):
 *     lut[i] = i;                                // i = 0..255
 *
 *   Encode with gamma g (e.g. sRGB-like, g = 2.2):
 *     lut[i] = round(pow(i / 255.0, 1.0 / g) * 255.0);
 *
 * @header:  block header; @header.type = CAMSS_PARAMS_GAMMA
 * @glut:    green channel gamma curve
 * @blut:    blue  channel gamma curve
 * @rlut:    red   channel gamma curve
 */
struct camss_params_gamma {
	struct v4l2_isp_params_block_header header;
	__u16 glut[CAMSS_GAMMA_LUT_SIZE];
	__u16 blut[CAMSS_GAMMA_LUT_SIZE];
	__u16 rlut[CAMSS_GAMMA_LUT_SIZE];
} __attribute__((aligned(8)));

#define CAMSS_PARAMS_OPE_MAX_PAYLOAD		\
	(sizeof(struct camss_params_wb_gain)	+\
	 sizeof(struct camss_params_chroma_enhan)	+\
	 sizeof(struct camss_params_color_correct)	+\
	 sizeof(struct camss_params_gamma))

/**
 * struct camss_params_aec_bhist - AEC Bayer histogram configuration
 *
 * Selects the region of the frame the AEC Bayer histogram,
 * &struct camss_stats_bhist, counts. The region is given in pixels of the
 * Bayer frame entering the ISP; every value must be even, as the histogram
 * counts 2x2 Bayer quads. A region reaching past the frame is clipped to it.
 *
 * @header: block header; @header.type = CAMSS_PARAMS_AEC_BHIST
 * @left:   horizontal offset of the region
 * @top:    vertical offset of the region
 * @width:  width of the region, at least 2
 * @height: height of the region, at least 2
 */
struct camss_params_aec_bhist {
	struct v4l2_isp_params_block_header header;
	__u16 left;
	__u16 top;
	__u16 width;
	__u16 height;
} __attribute__((aligned(8)));

#define CAMSS_IFE_DEMOSAIC_CLASSIFIER_A_MAX	400

/**
 * struct camss_params_ife_demosaic - IFE860 demosaic edge adjustments
 *
 * On the fitted IFE860, this block adjusts the active NV12 Bayer-to-RGB
 * path. A header-only disable restores the stream defaults for these
 * fields. The demosaic module remains enabled. RDI and other ISP blocks
 * are unaffected. The parameter buffer capacity is unchanged.
 *
 * @header: block header; @header.type = CAMSS_PARAMS_IFE_DEMOSAIC
 * @classifier_a: integer classifier A value, from 0 to
 *	CAMSS_IFE_DEMOSAIC_CLASSIFIER_A_MAX
 * @dynamic_green_clamp: dynamic green clamp enable, 0 or 1
 * @_pad: padding for 64-bit alignment, must be zero
 */
struct camss_params_ife_demosaic {
	struct v4l2_isp_block_header header;
	__u16 classifier_a;
	__u8 dynamic_green_clamp;
	__u8 _pad[5];
} __attribute__((aligned(8)));

#define CAMSS_IFE860_BLACK_LEVEL_MAX	0x3ffffU

/**
 * struct camss_params_ife_black_level - common Bayer black-level subtraction
 * @header: block header of type CAMSS_PARAMS_IFE_BLACK_LEVEL
 * @black_level: pedestal in the IFE's 18-bit input domain, from zero to
 *	CAMSS_IFE860_BLACK_LEVEL_MAX
 * @_pad: reserved, must be zero
 *
 * On SM7675 Uke, this block controls the pixel pipeline with NV12 output.
 * Input samples at the specified pedestal map to black. Remaining signal
 * is expanded with the hardware's bounded Q11 scale to retain headroom.
 * The input domain belongs to the IFE block and need not match a sensor's
 * RAW10 codes. The application supplies the calibrated input offset.
 * A header-only disable bypasses the block until it is explicitly enabled.
 */
struct camss_params_ife_black_level {
	struct v4l2_isp_block_header header;
	__u32 black_level;
	__u32 _pad;
} __attribute__((aligned(8)));

/**
 * struct camss_params_ife_crop_position - move the configured NV12 output crop
 * @header: block header of type CAMSS_PARAMS_IFE_CROP_POSITION
 * @left: horizontal position within the ISP input frame, in pixels
 * @top: vertical position within the ISP input frame, in pixels
 * @width: width of the configured crop and image buffer, in pixels
 * @height: height of the configured crop and image buffer, in pixels
 *
 * Configure an output crop through the subdevice before starting the pixel
 * stream. All fields are even. The dimensions must match the configured
 * output and the crop must fit within the input. The normal parameter
 * buffer capacity also applies to this block.
 *
 * A header-only disable restores the configured position. The DMA format,
 * crop dimensions and stream selections retain their configured values.
 */
struct camss_params_ife_crop_position {
	struct v4l2_isp_block_header header;
	__u16 left;
	__u16 top;
	__u16 width;
	__u16 height;
} __attribute__((aligned(8)));

#define CAMSS_PARAMS_IFE_MAX_PAYLOAD		\
	(sizeof(struct camss_params_wb_gain) +	\
	 sizeof(struct camss_params_color_correct) +	\
	 sizeof(struct camss_params_aec_bhist))

/**
 * enum camss_stats_block_type - CAMSS ISP statistics block identifiers
 *
 * Each value identifies one statistics block in a
 * V4L2_META_FMT_QCOM_ISP_STATS buffer. The value is placed in the @type field
 * of &struct v4l2_isp_block_header.
 *
 * @CAMSS_STATS_AEC_BHIST: AEC Bayer histogram, &struct camss_stats_bhist
 * @CAMSS_STATS_IFE860_AWB: IFE860 Bayer grid, &struct camss_stats_ife860_awb
 */
enum camss_stats_block_type {
	CAMSS_STATS_AEC_BHIST = 1,
	CAMSS_STATS_IFE860_AWB = 2,
};

/* Number of bins in a Bayer histogram. */
#define CAMSS_STATS_BHIST_BINS	1024

/**
 * struct camss_stats_bhist - Bayer histogram
 *
 * Histogram of the luma of each 2x2 Bayer quad inside the histogram's region,
 * over CAMSS_STATS_BHIST_BINS equal bins spanning its input range. Quads
 * whose luma falls outside the input range are not counted.
 *
 * @header: block header; @header.type = CAMSS_STATS_AEC_BHIST
 * @bins:   number of quads per bin
 */
struct camss_stats_bhist {
	struct v4l2_isp_block_header header;
	__u32 bins[CAMSS_STATS_BHIST_BINS];
} __attribute__((aligned(8)));

#define CAMSS_STATS_MAX_PAYLOAD		sizeof(struct camss_stats_bhist)

#define CAMSS_IFE860_AWB_COLS	16
#define CAMSS_IFE860_AWB_ROWS	12
#define CAMSS_IFE860_AWB_CHANNELS	5

/**
 * struct camss_stats_ife860_awb_cell - Bayer grid accumulators
 * @normal: normal sample accumulators in R, B, Gr, Gb, Y order
 * @saturated: saturated sample accumulators in the same order
 *
 * Each little-endian word contains a 34-bit sum at bits 33:0, and a
 * 16-bit sample count at bits 63:48. Reserved bits are zeroed.
 */
struct camss_stats_ife860_awb_cell {
	__le64 normal[CAMSS_IFE860_AWB_CHANNELS];
	__le64 saturated[CAMSS_IFE860_AWB_CHANNELS];
};

/**
 * struct camss_stats_ife860_awb - IFE860 Bayer grid statistics
 * @header: block header of type CAMSS_STATS_IFE860_AWB
 * @left: horizontal start in input Bayer pixels
 * @top: vertical start in input Bayer pixels
 * @tile_width: width of each cell in input Bayer pixels
 * @tile_height: height of each cell in input Bayer pixels
 * @cells: row-major grid of CAMSS_IFE860_AWB_ROWS by CAMSS_IFE860_AWB_COLS cells
 *
 * Queue msm_vfeN_awb before starting NV12 capture on the corresponding
 * pixel line. The node reports V4L2_META_FMT_QCOM_ISP_STATS. The payload
 * describes the sampling grid for this stream. Sequence numbers count
 * completed buffers on this node.
 */
struct camss_stats_ife860_awb {
	struct v4l2_isp_block_header header;
	__u16 left;
	__u16 top;
	__u16 tile_width;
	__u16 tile_height;
	struct camss_stats_ife860_awb_cell cells[CAMSS_IFE860_AWB_ROWS *
						    CAMSS_IFE860_AWB_COLS];
} __attribute__((aligned(8)));

/* V4L2_EVENT_PRIVATE_START + 0x860. Subscribe on the main PIX capture fd. */
#define V4L2_EVENT_CAMSS_IPP_TIMING	0x08000860
#define CAMSS_IPP_TIMING_VALID		(1U << 0)
#define CAMSS_IPP_TIMING_PREVIOUS_SOF	(1U << 1)

/**
 * struct camss_ipp_timing - V4L2_EVENT_CAMSS_IPP_TIMING data, native endian
 * @completion_ns: exact CLOCK_MONOTONIC timestamp of the image buffer
 * @completion_boot_ns: same completion in CLOCK_BOOTTIME for IIO correlation
 * @sof_ticks: matched receiver start, zero without CAMSS_IPP_TIMING_VALID
 * @eof_ticks: receiver end, zero without CAMSS_IPP_TIMING_VALID
 * @previous_eof_ticks: preceding receiver end, zero if invalid
 * @sequence: image buffer sequence, independent of the V4L2 event counter
 * @index: image buffer index
 * @csid: receiver index, not a sensor identity
 * @flags: valid pair and whether the previous start latch was selected
 * @reserved: zero
 *
 * Match sequence, index and timestamp on this stream. Receiver ticks are
 * not nanoseconds or exposure times. Reject missing or invalid pairs.
 */
struct camss_ipp_timing {
	__aligned_u64 completion_ns;
	__aligned_u64 completion_boot_ns;
	__aligned_u64 sof_ticks;
	__aligned_u64 eof_ticks;
	__aligned_u64 previous_eof_ticks;
	__u32 sequence;
	__u32 index;
	__u32 csid;
	__u32 flags;
	__u32 reserved[2];
};

#endif /* _UAPI_LINUX_QCOM_CAMSS_CONFIG_H */
