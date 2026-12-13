#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail

source_file=${1:?Supply the prepared dpu_rm.c}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cat >"$work/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define BIT(n) (1UL << (n))
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define DPU_ERROR(...) do {} while (0)
#define ENAVAIL 119
#define DSC_0 0
#define DSC_2 2
#define PINGPONG_0 0
#define PINGPONG_2 2
#define PINGPONG_MAX 13
#define for_each_set_bit(index, mask, size) \
    for ((index) = 0; (index) < (size); (index)++) \
        if (*(mask) & BIT(index))

struct dpu_rm {
    const void *dsc_blks[5];
};

struct dpu_global_state {
    uint32_t dsc_to_crtc_id[5];
    uint32_t pingpong_to_crtc_id[PINGPONG_MAX - PINGPONG_0];
};

struct msm_display_topology {
    unsigned int num_dsc, num_intf;
    bool uke_mst_dsc_singleton;
};
C

extract() {
    awk -v name="$1" '
        /^static / && !capture && index($0, " " name "(") {capture=1}
        capture {print}
        capture && /^}/ {done=1; exit}
        END {if (!done) exit 1}
    ' "$source_file" >>"$work/check.c"
}
for function in reserved_by_other _dpu_rm_pingpong_next_index _dpu_rm_pingpong_dsc_check \
    _dpu_rm_dsc_alloc _dpu_rm_dsc_alloc_pair _dpu_rm_reserve_dsc; do
    extract "$function"
done

cat >>"$work/check.c" <<'C'
int main(void)
{
    int hardware;
    struct dpu_rm rm = { .dsc_blks = { &hardware, &hardware } };
    struct dpu_global_state state = { .pingpong_to_crtc_id = {0, 1} };
    struct msm_display_topology top = { .num_dsc = 1, .num_intf = 1 };

    /* An even DSC route is free but only the odd one can serve PP1. */
    assert(_dpu_rm_reserve_dsc(&rm, &state, 1, &top, false) == 0);
    assert(state.dsc_to_crtc_id[0] == 0 && state.dsc_to_crtc_id[1] == 1);

    /* An unsuccessful multipath request preserves all existing ownership. */
    state = (struct dpu_global_state) {
        .dsc_to_crtc_id = {0, 7},
        .pingpong_to_crtc_id = {1, 1},
    };
    top = (struct msm_display_topology) { .num_dsc = 2, .num_intf = 2 };
    struct dpu_global_state saved = state;
    assert(_dpu_rm_reserve_dsc(&rm, &state, 1, &top, false) == -ENAVAIL);
    assert(memcmp(state.dsc_to_crtc_id, saved.dsc_to_crtc_id,
                  sizeof(state.dsc_to_crtc_id)) == 0);

    /* A single available pair cannot satisfy a four-DSC merge request. */
    rm.dsc_blks[4] = &hardware;
    state = (struct dpu_global_state) { .pingpong_to_crtc_id = {1, 1, 1, 1} };
    top = (struct msm_display_topology) { .num_dsc = 4, .num_intf = 2 };
    saved = state;
    assert(_dpu_rm_reserve_dsc(&rm, &state, 1, &top, false) == -ENAVAIL);
    assert(memcmp(state.dsc_to_crtc_id, saved.dsc_to_crtc_id,
                  sizeof(state.dsc_to_crtc_id)) == 0);

    top = (struct msm_display_topology) { .num_dsc = 2, .num_intf = 1 };
    assert(_dpu_rm_reserve_dsc(&rm, &state, 1, &top, false) == 0);
    assert(state.dsc_to_crtc_id[0] == 1 && state.dsc_to_crtc_id[1] == 1);
    assert(state.dsc_to_crtc_id[4] == 0);

    /* SM7675's unpaired route stays exclusive even with another free DSC. */
    rm.dsc_blks[2] = &hardware;
    state = (struct dpu_global_state) { .pingpong_to_crtc_id = {0, 0, 2} };
    top = (struct msm_display_topology) {
        .num_dsc = 1, .num_intf = 1, .uke_mst_dsc_singleton = true,
    };
    assert(_dpu_rm_reserve_dsc(&rm, &state, 2, &top, true) == 0);
    assert(state.dsc_to_crtc_id[0] == 0 && state.dsc_to_crtc_id[2] == 2);
    state.dsc_to_crtc_id[2] = 7;
    assert(_dpu_rm_reserve_dsc(&rm, &state, 2, &top, true) == -ENAVAIL);
    assert(state.dsc_to_crtc_id[0] == 0 && state.dsc_to_crtc_id[2] == 7);
    return 0;
}
C

"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -Wno-sign-compare \
    -fsanitize=undefined -fno-sanitize-recover=all "$work/check.c" -o "$work/check"
ulimit -c 0
"$work/check"
printf '%s\n' 'DSC allocation, rollback and SM7675 singleton routes passed'
