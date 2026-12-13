#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
dpu=$1/drivers/gpu/drm/msm/disp/dpu1
{
    cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define BIT(n) (1U << (n))
#define WB_0 1
#define INTF_0 1
#define CDM_0 1
#define MERGE_3D_0 1
#define DSPP_0 1
#define DSPP_MAX 5
#define trace_dpu_hw_ctl_clear_pending_flush(...) do {} while (0)
#define DPU_DEBUG_DRIVER(...) do {} while (0)

typedef uint32_t u32;
struct dpu_hw_blk_reg_map {
    u32 regs[128];
    u32 sticky_offset, sticky_bits, last_offset;
};
struct dpu_hw_intf_cfg {
    int merge_3d, intf, wb, cdm;
    u32 dsc, cwb;
};
struct dpu_hw_ctl {
    struct dpu_hw_blk_reg_map hw;
    struct {
        void (*clear_all_blendstages)(struct dpu_hw_ctl *);
        void (*set_active_lms)(struct dpu_hw_ctl *, void *);
        void (*set_active_fetch_pipes)(struct dpu_hw_ctl *, void *);
        void (*set_active_pipes)(struct dpu_hw_ctl *, void *);
    } ops;
    unsigned int clears;
    u32 pending_flush_mask, pending_intf_flush_mask, pending_wb_flush_mask;
    u32 pending_cwb_flush_mask, pending_periph_flush_mask, pending_merge_3d_flush_mask;
    u32 pending_dspp_flush_mask[DSPP_MAX - DSPP_0];
    u32 pending_dsc_flush_mask, pending_cdm_flush_mask;
    struct { u32 wb, cwb, merge_3d, cdm; } cwb_retire;
};

static void clear_blends(struct dpu_hw_ctl *ctl)
{
    ++ctl->clears;
}

static void clear_mask(struct dpu_hw_ctl *ctl, void *mask)
{
    assert(!mask);
    ++ctl->clears;
}

static u32 dpu_reg_read(struct dpu_hw_blk_reg_map *hw, u32 offset)
{
    return hw->regs[offset / 4];
}

static void dpu_reg_write(struct dpu_hw_blk_reg_map *hw, u32 offset, u32 value)
{
    if (offset == hw->sticky_offset)
        value |= hw->regs[offset / 4] & hw->sticky_bits;
    hw->regs[offset / 4] = value;
    hw->last_offset = offset;
}

#define DPU_REG_READ dpu_reg_read
#define DPU_REG_WRITE dpu_reg_write
C
    awk '$1 == "#define" && ($2 ~ /^CTL_(WB|CWB|MERGE_3D|DSPP|INTF|DSC|CDM|PERIPH)_.*/ ||
                           $2 == "CTL_FLUSH" || $2 ~ /^[A-Z0-9_]+_IDX$/) {print}' "$dpu/dpu_hw_ctl.c"
    sed -n '/^static inline void dpu_hw_ctl_clear_pending_flush(/,/^}/p;
            /^static inline void dpu_hw_ctl_trigger_flush_v1(/,/^}/p' "$dpu/dpu_hw_ctl.c"
    sed -n '/^static int dpu_hw_ctl_reset_intf_cfg_v1(/,/^}/p' "$dpu/dpu_hw_ctl.c"
    cat <<'C'
int main(void)
{
    struct dpu_hw_ctl ctl = {
        .ops = {clear_blends, clear_mask, clear_mask, clear_mask},
    };
    struct dpu_hw_intf_cfg cwb = {.wb = WB_0 + 2, .cwb = BIT(2) | BIT(3),
                                 .merge_3d = MERGE_3D_0 + 3, .cdm = BIT(1)};
    struct dpu_hw_intf_cfg standalone = {.wb = WB_0 + 1};

    dpu_reg_write(&ctl.hw, CTL_WB_ACTIVE, BIT(1) | BIT(2));
    dpu_reg_write(&ctl.hw, CTL_CWB_ACTIVE, BIT(0) | BIT(2) | BIT(3));
    dpu_reg_write(&ctl.hw, CTL_MERGE_3D_ACTIVE, BIT(0) | BIT(3));
    dpu_reg_write(&ctl.hw, CTL_INTF_ACTIVE, BIT(1) | BIT(2));
    dpu_reg_write(&ctl.hw, CTL_DSC_ACTIVE, BIT(0) | BIT(1));
    dpu_reg_write(&ctl.hw, CTL_CDM_ACTIVE, BIT(0) | BIT(1));

    assert(dpu_hw_ctl_reset_intf_cfg_v1(&ctl, &cwb) == 0);
    assert(ctl.clears == 0);
    assert(dpu_reg_read(&ctl.hw, CTL_WB_ACTIVE) == BIT(1));
    assert(dpu_reg_read(&ctl.hw, CTL_CWB_ACTIVE) == BIT(0));
    assert(dpu_reg_read(&ctl.hw, CTL_MERGE_3D_ACTIVE) == BIT(0));
    assert(dpu_reg_read(&ctl.hw, CTL_INTF_ACTIVE) == (BIT(1) | BIT(2)));
    assert(dpu_reg_read(&ctl.hw, CTL_DSC_ACTIVE) == (BIT(0) | BIT(1)));

    assert(dpu_reg_read(&ctl.hw, CTL_CDM_ACTIVE) == BIT(0));
    assert(dpu_reg_read(&ctl.hw, CTL_FLUSH) == 0);
    assert(ctl.cwb_retire.wb == BIT(2) && ctl.cwb_retire.cwb == (BIT(2) | BIT(3)));
    dpu_hw_ctl_clear_pending_flush(&ctl);
    ctl.pending_flush_mask = BIT(0) | BIT(INTF_IDX) | BIT(DSC_IDX);
    ctl.pending_intf_flush_mask = BIT(1);
    ctl.pending_dsc_flush_mask = BIT(2);
    dpu_hw_ctl_trigger_flush_v1(&ctl);
    assert(dpu_reg_read(&ctl.hw, CTL_WB_FLUSH) == BIT(2));
    assert(dpu_reg_read(&ctl.hw, CTL_CWB_FLUSH) == (BIT(2) | BIT(3)));
    assert(dpu_reg_read(&ctl.hw, CTL_MERGE_3D_FLUSH) == BIT(3));
    assert(dpu_reg_read(&ctl.hw, CTL_CDM_FLUSH) == BIT(1));
    assert(dpu_reg_read(&ctl.hw, CTL_INTF_FLUSH) == BIT(1));
    assert(dpu_reg_read(&ctl.hw, CTL_DSC_FLUSH) == BIT(2));
    assert(ctl.hw.last_offset == CTL_FLUSH);
    assert(dpu_reg_read(&ctl.hw, CTL_FLUSH) ==
           (ctl.pending_flush_mask | BIT(WB_IDX) | BIT(CWB_IDX) | BIT(MERGE_3D_IDX) | BIT(CDM_IDX)));
    assert(!ctl.cwb_retire.wb && !ctl.cwb_retire.cwb && !ctl.cwb_retire.merge_3d && !ctl.cwb_retire.cdm);

    dpu_hw_ctl_clear_pending_flush(&ctl);
    ctl.pending_flush_mask = BIT(0) | BIT(WB_IDX);
    dpu_hw_ctl_trigger_flush_v1(&ctl);
    assert(dpu_reg_read(&ctl.hw, CTL_WB_FLUSH) == 0);
    assert(dpu_reg_read(&ctl.hw, CTL_FLUSH) == ctl.pending_flush_mask);

    dpu_reg_write(&ctl.hw, CTL_CWB_ACTIVE, BIT(0) | BIT(2));
    ctl.hw.sticky_offset = CTL_CWB_ACTIVE;
    ctl.hw.sticky_bits = BIT(2);
    assert(dpu_hw_ctl_reset_intf_cfg_v1(&ctl, &cwb) == -EIO);
    assert(ctl.clears == 0 && !ctl.cwb_retire.wb && !ctl.cwb_retire.cwb);

    assert(dpu_hw_ctl_reset_intf_cfg_v1(&ctl, &standalone) == 0);
    assert(ctl.clears == 4);
}
C
} > "$work/test.c"

"$CC" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all "$work/test.c" -o "$work/test"
"$work/test"

sed -n '/^static void dpu_encoder_phys_wb_disable(/,/^}/p' "$dpu/dpu_encoder_phys_wb.c" |
    awk '/wait_for_commit_done\(phys_enc\)/ {wait=NR}
         /phys_cleanup\(phys_enc\)/ {reset=NR}
         /if \(ret\)/ {error=NR}
         /dpu_encoder_phys_wb_complete/ {release=NR}
         END {exit !(wait && wait<reset && reset<error && error<release)}'

sed -n '/^void dpu_encoder_helper_phys_cleanup(/,/^}/p' "$dpu/dpu_encoder.c" |
    awk '/ctl->ops.reset_intf_cfg\(ctl/ {route=NR}
         /The owning real-time encoder/ {retire=NR}
         /ctl->ops.trigger_flush\(ctl\)/ {flush=NR}
         END {exit !(route && route<retire && retire<flush)}'

printf 'CWB retirement defers only its block flushes to the real-time commit.\n'
