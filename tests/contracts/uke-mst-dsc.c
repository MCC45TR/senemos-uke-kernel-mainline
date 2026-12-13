/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint64_t u64;

#define BIT(i) (1UL << (i))
#define WRITE_ONCE(object, value) ((object) = (value))
#define lockdep_assert_held(lock) assert(*(lock))
#define DIV64_U64_ROUND_UP(value, divisor) (((value) + (divisor) - 1) / (divisor))
#define DRM_DP_BW_OVERHEAD_MST BIT(0)
#define DRM_DP_BW_OVERHEAD_SSC_REF_CLK BIT(2)
#define DRM_DP_BW_OVERHEAD_FEC BIT(3)
#define DRM_DP_BW_OVERHEAD_DSC BIT(4)
#define DP_DSC_ENABLE 0
#define DP_FEC_CONFIGURATION 1
#define DP_FEC_STATUS 2
#define DP_DECOMPRESSION_EN BIT(0)
#define DP_FEC_READY BIT(0)
#define DP_FEC_DECODE_EN_DETECTED BIT(0)
#define DP_FEC_DECODE_DIS_DETECTED BIT(1)
#define DP_FEC_UNCORR_BLK_ERROR_COUNT_CAP BIT(1)
#define DP_FEC_UNCORR_BLK_ERROR_COUNT BIT(1)
#define DP_FEC_ERR_COUNT_SEL_MASK (7 * BIT(1))
#define REG_DP_MAINLINK_CTRL 0

struct drm_display_mode { int clock, hdisplay; };
struct drm_dp_aux { bool plugged; int read_error; u8 regs[3]; unsigned int writes[3]; };
struct msm_dp { unsigned int active_stream_cnt; bool plugged; };
struct msm_dp_panel { unsigned int stream_id; bool dsc_active; };
struct msm_dp_mst {
	struct drm_dp_aux *dp_aux;
	struct msm_dp *msm_dp;
	bool mst_lock, root_decoder_programmed, root_decoder_enabled;
	struct { struct drm_dp_aux *decoder_aux; } mst_encoders[2];
};
struct msm_dp_ctrl_private {
	struct drm_dp_aux *aux;
	bool mst_fec_prepared, mst_fec_active, link_clks_on;
	int signal_error, signal_count;
	unsigned long mainlink_ctrl;
};

static int drm_dp_calc_pbn_mode(int clock, int bpp)
{
	return DIV64_U64_ROUND_UP((u64)clock * bpp * 64, 16ULL * 8 * 54 * 1000);
}

static int drm_dp_bw_overhead(int lanes, int pixels, int slices, int bpp, unsigned long flags)
{
	assert(lanes == 2 && bpp && pixels);
	assert(flags & DRM_DP_BW_OVERHEAD_MST);
	assert(flags & DRM_DP_BW_OVERHEAD_SSC_REF_CLK);
	assert(flags & DRM_DP_BW_OVERHEAD_FEC);
	assert(!!(flags & DRM_DP_BW_OVERHEAD_DSC) == !!slices);
	return 1030016;
}

static int drm_dp_dpcd_write_byte(struct drm_dp_aux *aux, unsigned int reg, u8 value)
{
	assert(aux->plugged);
	aux->regs[reg] = value;
	aux->writes[reg]++;
	return 0;
}

static int drm_dp_dpcd_read_byte(struct drm_dp_aux *aux, unsigned int reg, u8 *value)
{
	assert(aux->plugged);
	*value = aux->regs[reg];
	return aux->read_error;
}

static bool msm_dp_display_is_plugged(struct msm_dp *dp) { return dp->plugged; }
static bool msm_dp_aux_is_link_connected(struct drm_dp_aux *aux) { return aux->plugged; }

static unsigned long msm_dp_read_link(struct msm_dp_ctrl_private *ctrl, unsigned int reg)
{
	assert(reg == REG_DP_MAINLINK_CTRL && ctrl->link_clks_on);
	return ctrl->mainlink_ctrl;
}

static void msm_dp_write_link(struct msm_dp_ctrl_private *ctrl, unsigned int reg, unsigned long value)
{
	assert(reg == REG_DP_MAINLINK_CTRL && ctrl->link_clks_on);
	ctrl->mainlink_ctrl = value;
}

static int msm_dp_ctrl_signal_fec(struct msm_dp_ctrl_private *ctrl)
{
	ctrl->signal_count++;
	ctrl->mainlink_ctrl |= BIT(12);
	return ctrl->signal_error;
}

#include "packet-budget.inc"
#include "decoder.inc"
#include "fec.inc"

int main(void)
{
	struct drm_display_mode uhd = { 594000, 3840 }, qhd = { 299890, 2560 };
	struct drm_dp_aux root = { .plugged = true }, port = { .plugged = true };
	struct msm_dp dp = { .plugged = true };
	struct msm_dp_mst mst = { .dp_aux = &root, .msm_dp = &dp, .mst_lock = true };
	struct msm_dp_panel first = { .stream_id = 0 }, second = { .stream_id = 1 };
	struct msm_dp_ctrl_private ctrl = { .aux = &root, .link_clks_on = true };
	int pbn_uhd = msm_dp_mst_payload_pbn(&uhd, 8 << 4, 2, 2, true);
	int pbn_qhd = msm_dp_mst_payload_pbn(&qhd, 8 << 4, 1, 2, true);

	assert(pbn_uhd == 726 && pbn_qhd == 367);
	assert(DIV64_U64_ROUND_UP(pbn_uhd, 30) + DIV64_U64_ROUND_UP(pbn_qhd, 30) == 38);
	assert(msm_dp_mst_payload_pbn(&uhd, 24 << 4, 0, 2, true) > 30 * 63);
	assert(msm_dp_mst_payload_pbn(&qhd, 24 << 4, 0, 2, false) == 1067);
	assert(msm_dp_mst_payload_pbn(&qhd, 10 << 4, 1, 2, true) > pbn_qhd);

	assert(msm_dp_mst_decoder_enable(&mst, &first, &root) == 0);
	assert(msm_dp_mst_decoder_enable(&mst, &second, &root) == 0);
	assert(root.writes[DP_DSC_ENABLE] == 1);
	dp.active_stream_cnt = 1;
	msm_dp_mst_decoder_release(&mst, &first);
	assert(root.regs[DP_DSC_ENABLE] == DP_DECOMPRESSION_EN);
	dp.active_stream_cnt = 0;
	msm_dp_mst_decoder_release(&mst, &second);
	assert(!mst.root_decoder_enabled && root.writes[DP_DSC_ENABLE] == 2);

	assert(msm_dp_mst_decoder_enable(&mst, &first, &root) == 0);
	port.read_error = -EIO;
	assert(msm_dp_mst_decoder_enable(&mst, &second, &port) == -EIO);
	dp.active_stream_cnt = 1;
	msm_dp_mst_decoder_release(&mst, &second);
	assert(port.regs[DP_DSC_ENABLE] == 0 && root.regs[DP_DSC_ENABLE]);
	dp.plugged = false;
	dp.active_stream_cnt = 0;
	root.plugged = false;
	msm_dp_mst_decoder_release(&mst, &first);
	assert(!mst.root_decoder_enabled && root.writes[DP_DSC_ENABLE] == 3);

	root.plugged = true;
	assert(msm_dp_ctrl_mst_fec_prepare(&ctrl, DP_FEC_UNCORR_BLK_ERROR_COUNT_CAP) == 0);
	assert(msm_dp_ctrl_mst_fec_enable(&ctrl) == 0);
	assert(msm_dp_ctrl_mst_fec_prepare(&ctrl, 0) == 0);
	assert(msm_dp_ctrl_mst_fec_enable(&ctrl) == 0);
	assert(ctrl.signal_count == 1 && root.writes[DP_FEC_CONFIGURATION] == 1);
	msm_dp_ctrl_mst_fec_disable(&ctrl);
	assert(!ctrl.mst_fec_active && !ctrl.mst_fec_prepared && ctrl.mainlink_ctrl == 0);
	assert(root.regs[DP_FEC_CONFIGURATION] == 0);

	ctrl.signal_error = -ETIMEDOUT;
	assert(msm_dp_ctrl_mst_fec_prepare(&ctrl, 0) == 0);
	assert(msm_dp_ctrl_mst_fec_enable(&ctrl) == -ETIMEDOUT);
	assert(!ctrl.mst_fec_active && ctrl.mst_fec_prepared);
	root.plugged = false;
	msm_dp_ctrl_mst_fec_disable(&ctrl);
	assert(!ctrl.mst_fec_prepared && !(ctrl.mainlink_ctrl & BIT(12)));
	puts("MST PBN/slots, decoder route ownership and FEC session lifecycle passed");
	return 0;
}
