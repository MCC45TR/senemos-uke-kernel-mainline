#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
source=$(realpath -e -- "${1:?Pass the patched dpu_encoder.c}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cat > "$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>

#define DPU_DEBUG(...) ((void)0)
enum { DRM_MODE_ENCODER_DPMST, DRM_MODE_ENCODER_VIRTUAL, DRM_MODE_ENCODER_DSI };

struct drm_encoder { int encoder_type; };
struct dpu_encoder_phys {
	struct {
		bool (*is_valid_for_commit)(struct dpu_encoder_phys *);
	} ops;
};
struct dpu_encoder_virt {
	struct drm_encoder base;
	bool enabled;
	unsigned int num_phys_encs;
	struct dpu_encoder_phys *phys_encs[1];
};
#define to_dpu_encoder_virt(encoder) ((struct dpu_encoder_virt *)(encoder))
C
sed -n '/^bool dpu_encoder_is_valid_for_commit(/,/^}/p' "$source" >> "$work/check.c"
cat >> "$work/check.c" <<'C'
static bool valid_buffer(struct dpu_encoder_phys *phys) { (void)phys; return true; }
static bool invalid_buffer(struct dpu_encoder_phys *phys) { (void)phys; return false; }

int main(void)
{
	struct dpu_encoder_phys phys = { .ops.is_valid_for_commit = invalid_buffer };
	struct dpu_encoder_virt mst = { .base.encoder_type = DRM_MODE_ENCODER_DPMST };
	struct dpu_encoder_virt dsi = { .base.encoder_type = DRM_MODE_ENCODER_DSI };
	struct dpu_encoder_virt writeback = { .base.encoder_type = DRM_MODE_ENCODER_VIRTUAL,
					     .num_phys_encs = 1, .phys_encs = { &phys } };

	assert(!dpu_encoder_is_valid_for_commit(&mst.base));
	mst.enabled = true;
	assert(dpu_encoder_is_valid_for_commit(&mst.base));
	mst.enabled = false;
	assert(!dpu_encoder_is_valid_for_commit(&mst.base));
	assert(dpu_encoder_is_valid_for_commit(&dsi.base));
	assert(!dpu_encoder_is_valid_for_commit(&writeback.base));
	phys.ops.is_valid_for_commit = valid_buffer;
	assert(dpu_encoder_is_valid_for_commit(&writeback.base));
	return 0;
}
C
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror "$work/check.c" -o "$work/check"
"$work/check"
printf '%s\n' 'DPU kickoff: failed MST enable refused, active MST and existing DSI/writeback checks passed'
