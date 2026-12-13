#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
encoder=$1/drivers/gpu/drm/msm/disp/dpu1/dpu_encoder.c
{
    cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

#define MAX_PHYS_ENCODERS_PER_VIRTUAL 2
#define MAX_CHANNELS_PER_ENC 2
#define DSC_0 1
#define DPU_HW_BLK_DSC 2
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define BIT(index) (1U << (index))

struct dpu_hw_blk {
    unsigned int idx;
};

struct dpu_encoder_virt {
    struct dpu_hw_blk *hw_dsc[MAX_CHANNELS_PER_ENC];
    void *phys_encs[MAX_PHYS_ENCODERS_PER_VIRTUAL];
    unsigned int dsc_mask;
};

struct drm_encoder {
    struct dpu_encoder_virt instance;
    void *crtc;
};

struct test_kms {
    int rm;
};

static struct dpu_hw_blk blocks[] = {{DSC_0}, {DSC_0 + 1}};
static unsigned int lookups;

static struct dpu_encoder_virt *to_dpu_encoder_virt(struct drm_encoder *drm_enc)
{
    return &drm_enc->instance;
}

static struct dpu_hw_blk *to_dpu_hw_dsc(struct dpu_hw_blk *block)
{
    return block;
}

static int dpu_rm_get_assigned_resources(int *rm, void *state, void *crtc,
                                         int type, struct dpu_hw_blk **out,
                                         size_t count)
{
    assert(rm && state && crtc && type == DPU_HW_BLK_DSC && count == ARRAY_SIZE(blocks));
    for (size_t i = 0; i < count; ++i)
        out[i] = &blocks[i];
    ++lookups;
    return count;
}
C
    awk '/^bool dpu_encoder_use_dsc_merge\(/ { copying=1 }
         copying { print }
         copying && /^}/ { exit }' "$encoder"
    cat <<'C'
static void assign_dsc(struct drm_encoder *drm_enc, bool is_cwb_encoder)
{
    struct test_kms kms = {0};
    struct test_kms *dpu_kms = &kms;
    void *global_state = &kms;
    struct dpu_encoder_virt *dpu_enc = to_dpu_encoder_virt(drm_enc);
    struct dpu_hw_blk *hw_dsc[MAX_CHANNELS_PER_ENC];
    unsigned int dsc_mask = 0;
    int i;
C
    sed -n '/^static void dpu_encoder_virt_atomic_mode_set(/,/^}/ {
        /int num_dsc = 0;/p
        /if (!is_cwb_encoder)/,/dpu_enc->dsc_mask = dsc_mask;/p
    }' "$encoder"
    cat <<'C'
}

int main(void)
{
    struct drm_encoder encoder = {0};
    struct dpu_encoder_virt *virt = &encoder.instance;

    encoder.crtc = &encoder;
    virt->phys_encs[0] = &encoder;

    assign_dsc(&encoder, false);
    assert(lookups == 1 && virt->dsc_mask == (BIT(0) | BIT(1)));
    assert(dpu_encoder_use_dsc_merge(&encoder));

    /* Reassigning this encoder to a clone must clear any old DSC state. */
    assign_dsc(&encoder, true);
    assert(lookups == 1 && virt->dsc_mask == 0);
    assert(!virt->hw_dsc[0] && !virt->hw_dsc[1]);
    assert(!dpu_encoder_use_dsc_merge(&encoder));

    /* Reassigning to real-time output returns ownership of both blocks. */
    assign_dsc(&encoder, false);
    assert(lookups == 2 && virt->dsc_mask == (BIT(0) | BIT(1)));
    assert(dpu_encoder_use_dsc_merge(&encoder));
}
C
} > "$work/test.c"

"$CC" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all "$work/test.c" -o "$work/test"
"$work/test"
printf 'CWB retains a dedicated 3D merge and leaves DSC ownership with scanout.\n'
