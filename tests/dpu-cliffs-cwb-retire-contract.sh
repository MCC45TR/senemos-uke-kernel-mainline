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

#define BIT(n) (1U << (n))
#define WB_0 1
#define INTF_0 1
#define CDM_0 1
#define MERGE_3D_0 1
#define DPU_DEBUG_DRIVER(...) do {} while (0)

typedef uint32_t u32;
struct dpu_hw_blk_reg_map {
    u32 regs[128];
    u32 sticky_offset, sticky_bits;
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
}

#define DPU_REG_READ dpu_reg_read
#define DPU_REG_WRITE dpu_reg_write
C
    awk '$1 == "#define" && $2 ~ /^CTL_(WB|CWB|MERGE_3D|INTF|DSC|CDM)_(ACTIVE|MASTER)$/ {print}' "$dpu/dpu_hw_ctl.c"
    sed -n '/^static int dpu_hw_ctl_reset_intf_cfg_v1(/,/^}/p' "$dpu/dpu_hw_ctl.c"
    cat <<'C'
int main(void)
{
    struct dpu_hw_ctl ctl = {
        .ops = {clear_blends, clear_mask, clear_mask, clear_mask},
    };
    struct dpu_hw_intf_cfg cwb = {.wb = WB_0 + 2, .cwb = BIT(2) | BIT(3),
                                 .merge_3d = MERGE_3D_0 + 3};
    struct dpu_hw_intf_cfg standalone = {.wb = WB_0 + 1};

    dpu_reg_write(&ctl.hw, CTL_WB_ACTIVE, BIT(1) | BIT(2));
    dpu_reg_write(&ctl.hw, CTL_CWB_ACTIVE, BIT(0) | BIT(2) | BIT(3));
    dpu_reg_write(&ctl.hw, CTL_MERGE_3D_ACTIVE, BIT(0) | BIT(3));
    dpu_reg_write(&ctl.hw, CTL_INTF_ACTIVE, BIT(1) | BIT(2));
    dpu_reg_write(&ctl.hw, CTL_DSC_ACTIVE, BIT(0) | BIT(1));

    assert(dpu_hw_ctl_reset_intf_cfg_v1(&ctl, &cwb) == 0);
    assert(ctl.clears == 0);
    assert(dpu_reg_read(&ctl.hw, CTL_WB_ACTIVE) == BIT(1));
    assert(dpu_reg_read(&ctl.hw, CTL_CWB_ACTIVE) == BIT(0));
    assert(dpu_reg_read(&ctl.hw, CTL_MERGE_3D_ACTIVE) == BIT(0));
    assert(dpu_reg_read(&ctl.hw, CTL_INTF_ACTIVE) == (BIT(1) | BIT(2)));
    assert(dpu_reg_read(&ctl.hw, CTL_DSC_ACTIVE) == (BIT(0) | BIT(1)));

    dpu_reg_write(&ctl.hw, CTL_CWB_ACTIVE, BIT(0) | BIT(2));
    ctl.hw.sticky_offset = CTL_CWB_ACTIVE;
    ctl.hw.sticky_bits = BIT(2);
    assert(dpu_hw_ctl_reset_intf_cfg_v1(&ctl, &cwb) == -EIO);
    assert(ctl.clears == 0);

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

printf 'CWB retirement isolates active state and retains failed completion checks.\n'
