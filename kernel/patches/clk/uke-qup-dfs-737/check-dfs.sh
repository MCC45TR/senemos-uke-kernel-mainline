#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

tree=$(realpath -e -- "$1")
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
source=$tree/drivers/clk/qcom/clk-rcg2.c
awk '
    /^#define (CFG_(SRC_SEL|MODE)_(MASK|SHIFT)|MAX_PERF_LEVEL|SE_CMD_DFSR_OFFSET|SE_PERF_(M_|N_)?DFSR\()/ {print}
    /^static int clk_rcg2_dfs_populate_freq\(/ {emit=1}
    /^static int clk_rcg2_dfs_determine_rate\(/ {emit=0}
    /^clk_rcg2_dfs_recalc_rate\(/ {print "static unsigned long"; emit=1}
    /^static const struct clk_ops clk_rcg2_dfs_ops/ {emit=0}
    emit {print}
' "$source" > "$work/dfs.inc"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror \
    -I "$work" "$assets/check-dfs.c" -o "$work/check-dfs"
"$work/check-dfs"
