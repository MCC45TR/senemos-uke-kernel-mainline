// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the driver's HPD request parser against a memory-backed AUX sink. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint32_t u32;
struct mutex { int unused; };
#include "dp-types.h"
struct drm_dp_aux {
	u8 regs[DP_PSR_ESI + 1];
	int reads, block_reads, psr_reads, irq_reads, test_reads;
	int fail_addr, poison_byte, residual;
	bool byte_only;
};
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define DRM_ERROR(...) ((void)0)
#define drm_dbg_dp(...) ((void)0)

static ssize_t drm_dp_dpcd_read(struct drm_dp_aux *aux, unsigned int reg,
				void *buf, size_t n)
{
	assert(n && n <= 8 && reg + n <= sizeof(aux->regs));
	aux->reads++;
	aux->block_reads += n == 8;
	aux->psr_reads += reg == DP_PSR_ERROR_STATUS || reg == DP_PSR_ESI;
	aux->irq_reads += reg == DP_DEVICE_SERVICE_IRQ_VECTOR;
	aux->test_reads += reg == DP_TEST_REQUEST;
	if (aux->byte_only && n > 1)
		return -EIO;
	if (aux->fail_addr >= (int)reg && aux->fail_addr < (int)(reg + n)) {
		memset(buf, aux->poison_byte, n);
		return aux->residual;
	}
	memcpy(buf, aux->regs + reg, n);
	return n;
}
#include "dp-aux.h"

static bool drm_dp_clock_recovery_ok(const u8 *status, int lanes)
{
	assert(lanes == 2);
	return (status[0] & 0x11) == 0x11;
}

static bool drm_dp_channel_eq_ok(const u8 *status, int lanes)
{
	assert(lanes == 2);
	return (status[0] & 0x77) == 0x77 && (status[2] & 1);
}

static int training_error;

static int msm_dp_link_parse_phy_test_params(struct msm_dp_link_private *link)
{
	return !link;
}

static int msm_dp_link_parse_link_training_params(struct msm_dp_link_private *link)
{
	assert(link);
	return training_error;
}

static int msm_dp_link_parse_video_pattern_params(struct msm_dp_link_private *link)
{
	return !link;
}

static int msm_dp_link_parse_audio_pattern_params(struct msm_dp_link_private *link)
{
	return !link;
}

static int msm_dp_link_process_link_training_request(struct msm_dp_link_private *link)
{
	return link->request.test_requested == DP_TEST_LINK_TRAINING ? 0 : -EINVAL;
}

static int msm_dp_link_process_phy_test_pattern_request(struct msm_dp_link_private *link)
{
	return link->request.test_requested == DP_TEST_LINK_PHY_TEST_PATTERN ? 0 : -EINVAL;
}

#include "dp-status-under-test.h"

struct msm_dp_display_private {
	struct {
		bool is_edp;
		struct fixture_pdev {
			struct { const char *of_node; } dev;
		} *pdev;
	} msm_dp_display;
	struct fixture_panel {
		u8 dpcd[DP_RECEIVER_CAP_SIZE];
		struct { u8 version; } psr_cap;
	} *panel;
	bool plugged;
	bool sink_mst_capable;
};
#define READ_ONCE(x) (x)
#define of_device_is_compatible(node, str) (!strcmp(node, str))
#include "dp-sst.h"

static void test_topology(void)
{
	struct fixture_panel panel = {};
	struct fixture_pdev hw = {};
	struct msm_dp_display_private dp = { .msm_dp_display.pdev = &hw, .panel = &panel };

	for (unsigned int mask = 0; mask < 128; ++mask) {
		hw.dev.of_node = mask & 1 ? "qcom,sm8650-dp" : "qcom,sm7675-dp";
		dp.msm_dp_display.is_edp = mask & 2;
		dp.plugged = !(mask & 4);
		dp.sink_mst_capable = mask & 8;
		panel.dpcd[DP_DPCD_REV] = mask & 16 ? 0 : 0x14;
		panel.dpcd[DP_EDP_CONFIGURATION_CAP] = mask & 32;
		panel.psr_cap.version = mask & 64;
		assert(msm_dp_use_sst_status(&dp) == !mask);
	}
}

static struct msm_dp_link_private controller;
static struct drm_dp_aux sink;

static struct msm_dp_link *reset(void)
{
	struct msm_dp_link *link = &controller.msm_dp_link;

	memset(&controller, 0, sizeof(controller));
	memset(&sink, 0, sizeof(sink));
	controller.aux = &sink;
	link->link_params.num_lanes = 2;
	link->sink_count = 1;
	sink.fail_addr = -1;
	sink.residual = -EIO;
	sink.poison_byte = 0xff;
	sink.regs[DP_SINK_COUNT] = 1;
	sink.regs[DP_LANE0_1_STATUS] = 0x77;
	sink.regs[DP_LANE_ALIGN_STATUS_UPDATED] = 1;
	training_error = 0;
	return link;
}

static void test_idle(void)
{
	struct msm_dp_link *link = reset();

	assert(msm_dp_link_process_request(link, true) == -EINVAL);
	assert(!link->sink_request && !link->test_response);
	assert(sink.reads == 1 && sink.block_reads == 1 && !sink.psr_reads);
	link = reset();
	assert(msm_dp_link_process_request(link, false) == -EINVAL);
	assert(sink.reads == 5 && !sink.block_reads && sink.psr_reads == 2);
	assert(sink.irq_reads == 1 && !link->sink_request);
}

static void test_downstream(void)
{
	for (unsigned int raw = 0; raw < 256; raw++) {
		struct msm_dp_link *link = reset();
		u8 count = DP_GET_SINK_COUNT(raw);
		int rc;

		sink.regs[DP_SINK_COUNT] = raw;
		sink.regs[DP_LANE0_1_STATUS + 5] = raw ^ 0xa5;
		rc = msm_dp_link_process_request(link, true);
		assert(link->sink_count == count && sink.reads == 1);
		assert(rc == (count == 1 ? -EINVAL : 0));
		assert(link->sink_request == (count == 1 ? 0 : DS_PORT_STATUS_CHANGED));
		assert(!memcmp(controller.link_status, sink.regs + DP_LANE0_1_STATUS,
			       DP_LINK_STATUS_SIZE));
		assert(msm_dp_link_process_request(link, true) == -EINVAL);
		assert(!link->sink_request);
		sink.regs[DP_LANE_ALIGN_STATUS_UPDATED] |= DP_DOWNSTREAM_PORT_STATUS_CHANGED;
		assert(msm_dp_link_process_request(link, true) == 0);
		assert(link->sink_request == DS_PORT_STATUS_CHANGED);
		assert(sink.reads == 3 && !sink.psr_reads);
	}
}

static void test_irq(void)
{
	const u8 requests[] = {
		DP_TEST_LINK_VIDEO_PATTERN, DP_TEST_LINK_AUDIO_PATTERN,
		DP_TEST_LINK_TRAINING, DP_TEST_LINK_PHY_TEST_PATTERN, DP_TEST_LINK_EDID_READ,
	};

	for (int i = 0; i < 2; ++i) {
		for (size_t k = 0; k < sizeof(requests); k++) {
			struct msm_dp_link *link = reset();
			u8 request = requests[k];
			int rc;

			sink.regs[DP_DEVICE_SERVICE_IRQ_VECTOR] = DP_AUTOMATED_TEST_REQUEST;
			sink.regs[DP_TEST_REQUEST] = request;
			rc = msm_dp_link_process_request(link, i);
			assert(rc == (request == DP_TEST_LINK_AUDIO_PATTERN ? -EINVAL : 0));
			assert(link->sink_request == request);
			assert(link->test_response == (request == DP_TEST_LINK_EDID_READ ?
						       DP_TEST_EDID_CHECKSUM_WRITE : DP_TEST_ACK));
			assert(sink.test_reads == 1 && sink.block_reads == i);
			assert(sink.irq_reads == !i && (!i || !sink.psr_reads));
		}
		struct msm_dp_link *link = reset();

		sink.regs[DP_DEVICE_SERVICE_IRQ_VECTOR] = DP_AUTOMATED_TEST_REQUEST;
		sink.regs[DP_TEST_REQUEST] = DP_TEST_LINK_TRAINING;
		training_error = -ERANGE;
		assert(msm_dp_link_process_request(link, i) == -ERANGE);
		assert(link->test_response == DP_TEST_NAK);
		sink.regs[DP_DEVICE_SERVICE_IRQ_VECTOR] = 0;
		sink.regs[DP_LANE0_1_STATUS] = 0;
		assert(msm_dp_link_process_request(link, i) == 0);
		assert(link->sink_request == DP_LINK_STATUS_UPDATED && !link->test_response);
	}
}

static void test_failure(void)
{
	for (int i = 0; i < 8; ++i) {
		struct msm_dp_link *link = reset();

		sink.regs[DP_SINK_COUNT] = 4;
		sink.fail_addr = DP_SINK_COUNT + i;
		assert(msm_dp_link_process_request(link, true) == -EIO);
		assert(!link->sink_request && link->sink_count == 1);
		assert(!sink.psr_reads && !sink.test_reads);
		sink.fail_addr = -1;
		assert(msm_dp_link_process_request(link, true) == 0);
		assert(link->sink_request == DS_PORT_STATUS_CHANGED);
		link = reset();
		sink.fail_addr = DP_SINK_COUNT;
		sink.residual = i;
		assert(msm_dp_link_process_request(link, true) == -EPROTO);
		assert(link->sink_count == 1 && !link->sink_request && !sink.test_reads);
	}
	struct msm_dp_link *link = reset();

	sink.byte_only = true;
	assert(msm_dp_link_process_request(link, true) == -EINVAL);
	assert(!link->sink_request && link->sink_count == 1);
	assert(sink.reads == 9 && sink.irq_reads == 1 && !sink.psr_reads);
	sink.regs[DP_DEVICE_SERVICE_IRQ_VECTOR] = DP_AUTOMATED_TEST_REQUEST;
	sink.fail_addr = DP_TEST_REQUEST;
	assert(msm_dp_link_process_request(link, true) == -EIO);
	assert(!link->sink_request && !link->test_response);
	sink.byte_only = false;
	sink.residual = 0;
	assert(msm_dp_link_process_request(link, true) == -EPROTO);
	assert(!link->sink_request && !link->test_response);

	for (int offset = DP_PSR_ERROR_STATUS; offset <= DP_PSR_ESI; offset++) {
		for (int rc = -1; rc <= 0; ++rc) {
			link = reset();
			sink.fail_addr = offset;
			sink.residual = rc;
			sink.regs[DP_LANE0_1_STATUS] = 0;
			assert(msm_dp_link_process_request(link, false) == 0);
			assert(link->sink_request == DP_LINK_STATUS_UPDATED);
		}
		link = reset();
		sink.regs[DP_LANE0_1_STATUS] = 0;
		sink.regs[offset] = 1;
		assert(msm_dp_link_process_request(link, false) == 0);
		assert(!link->sink_request);
		assert(sink.psr_reads == (offset == DP_PSR_ERROR_STATUS ? 1 : 2));
	}
}

int main(void)
{
	test_topology();
	test_idle();
	test_downstream();
	test_irq();
	test_failure();
	puts("DP link status, sink changes, test requests, fallback and PSR checks passed");
	return 0;
}
