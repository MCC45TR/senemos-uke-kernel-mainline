#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

tree=${1:?Supply the prepared kernel source tree}
dpu=$tree/drivers/gpu/drm/msm/disp/dpu1
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

cat > "$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define DPU_SSPP_CURSOR 1
#define DPU_SSPP_INLINE_ROTATION 2
#define BIT(i) (1UL << (i))
#define test_bit(i, bits) (!!(*(bits) & BIT(i)))

struct drm_crtc { struct { uint32_t id; } base; };
struct dpu_sspp_cfg {
    unsigned int type;
    unsigned long features;
    struct { struct { unsigned int len; } scaler_blk, csc_blk; } *sblk;
};
struct dpu_hw_sspp {
    struct dpu_sspp_cfg *cap;
    struct { bool setup_scaler; } ops;
};
struct dpu_rm { struct dpu_hw_sspp *hw_sspp[3]; };
struct dpu_global_state { uint32_t sspp_to_crtc_id[3]; };
C

awk '/^struct dpu_rm_sspp_requirements / { capture=1 }
    capture { print }
    capture && /^};/ { done=1; exit }
    END { if (!done) exit 1 }
' "$dpu/dpu_rm.h" >> "$work/check.c"
awk '/^static struct dpu_hw_sspp \*dpu_rm_try_sspp\(/ { capture=1 }
    capture { print }
    capture && /^}/ { done=1; exit }
    END { if (!done) exit 1 }
' "$dpu/dpu_rm.c" >> "$work/check.c"

cat >> "$work/check.c" <<'C'
int main(void)
{
    struct drm_crtc crtc = { .base.id = 10 };
    struct dpu_global_state state = {0};
    __typeof__(*(((struct dpu_sspp_cfg *)0)->sblk)) rgb = {0}, scaler = { .scaler_blk.len = 1 };
    struct dpu_sspp_cfg generic = { .type = 1, .sblk = &rgb };
    struct dpu_sspp_cfg cursor = { .type = 1, .features = BIT(DPU_SSPP_CURSOR), .sblk = &rgb };
    struct dpu_sspp_cfg vig = { .type = 2, .sblk = &scaler };
    struct dpu_hw_sspp hw[] = { { .cap = &generic }, { .cap = &cursor }, { .cap = &vig } };
    struct dpu_rm rm = { .hw_sspp = { &hw[0], &hw[1], &hw[2] } };
    struct dpu_rm_sspp_requirements reqs = { .cursor = true };

    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 1) == &hw[1]);
    assert(state.sspp_to_crtc_id[0] == 0 && state.sspp_to_crtc_id[1] == 10);
    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 1) == NULL);
    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 2) == NULL);

    state.sspp_to_crtc_id[1] = 11;
    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 1) == NULL);
    assert(state.sspp_to_crtc_id[1] == 11);
    reqs.cursor = false;
    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 1) == &hw[0]);

    state = (struct dpu_global_state) {0};
    reqs = (struct dpu_rm_sspp_requirements) { .cursor = true, .scale = true };
    assert(dpu_rm_try_sspp(&rm, &state, &crtc, &reqs, 1) == NULL);
    assert(state.sspp_to_crtc_id[1] == 0);
    return 0;
}
C

"${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/check.c" -o "$work/check"
ulimit -c 0
"$work/check"
printf 'Cliffs cursor-only SSPP selection, exclusion and fallback checks passed.\n'
