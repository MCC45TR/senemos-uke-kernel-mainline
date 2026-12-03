# QUP serial engine DFS clocks (Linux 7.3.7)

Date: 3 December 2026.

## Problem

The boot firmware enables DFS on 11 of the 15 QUP serial engine RCGs
(`SE_CMD_DFSR` bit 0). GENI then selects the source clock with a DFS perf
level written to `SE_GENI_CLK_SEL`. `gcc-cliffs` registers these RCGs with
static frequency tables, so GENI builds its clock table from the static list
and writes a list position instead of a hardware perf level.

QUP0 SE4 (touchscreen SPI) DFS levels read from the RCG: 19.2, 32, 48, 64, 96,
100 and 120 MHz. The static list starts with 7.3728, 14.7456 and 19.2 MHz.
A 19.2 MHz request selects position 2, and the hardware runs level 2: 48 MHz.

## Change

`01-*.patch` lists the QUP RCGs in `qcom_cc_driver_data.dfs_rcgs`, as other
Qualcomm GCC drivers do. `clk_rcg2_enable_dfs()` leaves an RCG with DFS
disabled unchanged. `clk_rcg2_dfs_ops` gains the regmap vdd vote callbacks of
`clk_rcg2_ops`, so a DFS RCG keeps its CX vote.

This source layer requires the listed kernel post-patch input files.
Invoke `build-with-layer.sh KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]`
to apply it for a wrapped build command. The wrapper verifies both sets
of hashes and restores the source after the command exits.
