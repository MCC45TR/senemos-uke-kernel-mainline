/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>

#include "uke-fs19xx-vi-apm.h"

static void check_replies(void)
{
	struct uke_vi_read identity = { .endpoint = 1, .port = 0x10000000, .token = 2 };
	struct uke_rb_envelope hdr = {
		.header_words = 6, .packet_bytes = 28, .source_domain = 2,
		.destination_domain = 3, .source_port = 1,
		.destination_port = 0x10000000, .token = 2, .opcode = 0x02001001,
	};
	uke_rb_u8 response[8] = { 0 };
	uke_rb_u32 handle = 0;

	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 4, &handle) == -EPROTO);
	uke_rb_put(response, 0x1246);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 3, &handle) == -EPROTO);
	hdr.token--;
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 4, &handle) == -ENOENT);
	hdr.token++;
	hdr.source_port = 0x6f00;
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 4, &handle) == -ENOENT);
	hdr.source_port = 1;
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_UNMAP, response, 4, &handle) == -ENOENT);
	assert(!handle);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 4, &handle) == 0);
	assert(handle == 0x1246);
	hdr.opcode = 0x02001005;
	hdr.packet_bytes = 32;
	uke_rb_put(response, UKE_VI_APM_MAP);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 8, &handle) == -ENOENT);
	uke_rb_put(response + 4, 1);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_MAP, response, 8, &handle) == -EREMOTEIO);
	uke_rb_put(response + 4, 0);
	uke_rb_put(response, UKE_VI_APM_CLOSE);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_UNMAP, response, 8, &handle) == -ENOENT);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_CLOSE, response, 8, &handle) == 0);
	uke_rb_put(response, UKE_VI_APM_UNMAP);
	assert(uke_vi_apm_reply(&hdr, &identity, UKE_VI_APM_UNMAP, response, 8, &handle) == 0);
	assert(handle == 0x1246);
}

struct uke_vi_port {
	bool operation, graph_closed, mapping_unknown;
	uke_rb_u32 map_handle;
	void *port;
};

#define scoped_guard(kind, lock) for (bool once = (*(lock) = true); once; once = false)

static int close_error, unmap_error;
static unsigned int closes, unmaps, releases;

static int uke_vi_port_close_graph(struct uke_vi_port *vi)
{
	assert(vi->operation && !vi->graph_closed);
	closes++;
	vi->graph_closed = !close_error;
	return close_error;
}

static int uke_vi_port_unmap(struct uke_vi_port *vi)
{
	assert(vi->operation && vi->graph_closed && vi->map_handle);
	unmaps++;
	if (!unmap_error)
		vi->map_handle = 0;
	return unmap_error;
}

static void gpr_free_port(void *port)
{
	assert(port);
	releases++;
}

static void kfree(struct uke_vi_port *vi)
{
	assert(vi->graph_closed && !vi->mapping_unknown && !vi->map_handle);
	releases++;
}

#include "vi-close.inc"

int main(void)
{
	struct uke_vi_port vi = { .map_handle = 0x1246, .port = &vi };
	struct uke_vi_port timed_out_map = { .mapping_unknown = true, .port = &timed_out_map };

	check_replies();
	close_error = -ETIMEDOUT;
	assert(uke_vi_port_close(&vi) == -ETIMEDOUT);
	assert(closes == 1 && !unmaps && !releases);
	close_error = 0;
	unmap_error = -EREMOTEIO;
	assert(uke_vi_port_close(&vi) == -EREMOTEIO);
	assert(closes == 2 && unmaps == 1 && !releases);
	unmap_error = 0;
	assert(uke_vi_port_close(&vi) == 0);
	assert(closes == 2 && unmaps == 2 && releases == 2);
	assert(uke_vi_port_close(&timed_out_map) == -EAGAIN);
	assert(closes == 3 && unmaps == 2 && releases == 2);
	puts("FS19xx VI APM: tagged map, close and unmap responses and failure retention passed.");
	return 0;
}
