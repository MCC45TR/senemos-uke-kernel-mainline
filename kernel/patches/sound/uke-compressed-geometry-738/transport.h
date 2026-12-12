// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
typedef uint16_t u16;
#define ALIGN(n, a) (((n) + (a) - 1) & ~((a) - 1))
#define IS_ERR(p) (!(p))
#define PTR_ERR(p) (-ENOMEM)
#define dev_err(...) ((void)0)
#define __free(fn) __attribute__((cleanup(release)))
struct gpr_pkt { uint32_t words[6]; };
#define GPR_HDR_SIZE sizeof(struct gpr_pkt)
struct q6apm_graph { struct { unsigned int id; } *port; };
struct audioreach_module { unsigned int instance_id; };
struct audioreach_module_config {
	uint32_t fmt, num_channels, bit_width, bits_per_sample, sample_rate;
	uint8_t channel_map[AR_PCM_MAX_NUM_CHANNEL];
	struct snd_codec codec;
};
static int alloc_failure, send_failure, outstanding, sent;
static size_t grant;
static unsigned char packet[128];
static void release(struct gpr_pkt **p)
{
	if (*p) {
		free(*p);
		outstanding--;
	}
}
static void *audioreach_alloc_cmd_pkt(size_t n, int cmd, int token, int port, int iid)
{
	assert(cmd == APM_CMD_SET_CFG && !token && port == 7 && iid == 55);
	assert(!outstanding && n < sizeof(packet));
	if (alloc_failure)
		return NULL;
	grant = n;
	outstanding++;
	return calloc(1, GPR_HDR_SIZE + APM_CMD_HDR_SIZE + n);
}
static int audioreach_graph_send_cmd_sync(struct q6apm_graph *g, void *p, int token)
{
	assert(g && !token && outstanding == 1);
	memcpy(packet, p + GPR_HDR_SIZE + APM_CMD_HDR_SIZE, grant);
	sent++;
	return send_failure;
}
