/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "packet-regs.inc"

typedef uint8_t u8;
typedef uint32_t u32;

#define BIT(n) (1U << (n))
#define BUILD_BUG_ON(condition) _Static_assert(!(condition), #condition)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define MSM_DP_DSC_RGB_PPS_BYTES 88
#define DP_STREAM_1 1

struct drm_dsc_config { unsigned int bits_per_pixel; };
struct drm_dsc_picture_parameter_set { u8 data[128]; };
struct dp_sdp_header { u8 data[4]; };
struct msm_dp_dsc_config {
	struct drm_dsc_config dsc;
	u32 dto_count, compression_ctrl;
};
struct msm_dp_panel {
	unsigned int stream_id;
	struct msm_dp_dsc_config dsc;
};
struct msm_dp_panel_private {
	struct msm_dp_panel msm_dp_panel;
	u32 link[0x770 / 4], video[0x9c / 4];
	unsigned int writes[0x770 / 4];
};

static u32 msm_dp_read_pn(struct msm_dp_panel_private *panel, u32 offset)
{
	assert(offset < sizeof(panel->video) && offset % 4 == 0);
	return panel->video[offset / 4];
}

static void msm_dp_write_pn(struct msm_dp_panel_private *panel, u32 offset, u32 value)
{
	assert(offset < sizeof(panel->video) && offset % 4 == 0);
	panel->video[offset / 4] = value;
}

static u32 msm_dp_read_link(struct msm_dp_panel_private *panel, u32 offset)
{
	assert(offset < sizeof(panel->link) && offset % 4 == 0);
	return panel->link[offset / 4];
}

static void msm_dp_write_link(struct msm_dp_panel_private *panel, u32 offset, u32 value)
{
	assert(offset < sizeof(panel->link) && offset % 4 == 0);
	panel->link[offset / 4] = value;
	panel->writes[offset / 4]++;
}

static void msm_dp_panel_config_dto(struct msm_dp_panel *panel, bool ack)
{
	assert(panel && ack);
}

static void drm_dsc_pps_payload_pack(struct drm_dsc_picture_parameter_set *pps,
				     const struct drm_dsc_config *config)
{
	assert(config->bits_per_pixel == 128);
	memset(pps, 0x23, sizeof(*pps));
}

static void drm_dsc_dp_pps_header_init(struct dp_sdp_header *header)
{
	memset(header, 0x7f, sizeof(*header));
}

static u32 get_unaligned_le32(const u8 *data)
{
	return (u32)data[0] | ((u32)data[1] << 8) | ((u32)data[2] << 16) | ((u32)data[3] << 24);
}

static u8 msm_dp_utils_calculate_parity(u8 data) { return data ^ 0x15; }
static u8 msm_dp_dsc_word_parity(u32 data) { return data ^ (data >> 24); }

#include "packet-kernel.inc"

int main(void)
{
	struct msm_dp_panel_private panel = {0};
	const u32 stream0_config = 0x180, stream1_config = 0x560;
	const u32 stream0_flush = 0x2f8, stream1_flush = 0x2fc;

	panel.msm_dp_panel.dsc.dsc.bits_per_pixel = 128;
	panel.msm_dp_panel.dsc.compression_ctrl = 0x123;
	msm_dp_panel_config_dsc(&panel.msm_dp_panel);
	assert(panel.link[stream0_config / 4] == 0x123);
	assert(panel.writes[stream0_flush / 4] == 1);
	assert(!panel.writes[stream1_config / 4] && !panel.writes[stream1_flush / 4]);

	panel.msm_dp_panel.stream_id = DP_STREAM_1;
	panel.msm_dp_panel.dsc.dsc.bits_per_pixel = 0;
	msm_dp_panel_config_dsc(&panel.msm_dp_panel);
	assert(panel.link[stream0_config / 4] == 0x123 && panel.writes[stream1_config / 4] == 1);
	assert(!panel.writes[stream1_flush / 4]);

	panel.msm_dp_panel.dsc.dsc.bits_per_pixel = 128;
	panel.msm_dp_panel.dsc.compression_ctrl = 0x321;
	msm_dp_panel_config_dsc(&panel.msm_dp_panel);
	assert(panel.link[stream0_config / 4] == 0x123);
	assert(panel.link[stream1_config / 4] == 0x321);
	assert(panel.writes[stream0_flush / 4] == 1 && panel.writes[stream1_flush / 4] == 1);
	for (u32 reg = 0x564; reg <= 0x5dc; reg += 4)
		assert(panel.writes[reg / 4] == 1);
	assert(!panel.writes[0x5e0 / 4]);

	puts("SM7675 PPS and flush banks passed SST, uncompressed MST coexistence and stream-one payload bounds");
	return 0;
}
