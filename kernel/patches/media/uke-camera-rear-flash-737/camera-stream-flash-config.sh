#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Resolve the two built-in sensor settings after the signed seed checks.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
action=$1
shift
settings=(VIDEO_OV08D10 VIDEO_OV13B10)

expect_setting()
{
    local config=$1 symbol=$2 value=$3
    [[ $(grep -Ec "^(# )?CONFIG_${symbol}(=| is not set$)" "$config") == 1 ]]
    grep -Fxq "CONFIG_${symbol}=$value" "$config"
}

case $action in
    project)
        [[ $# == 1 ]]
        for symbol in "${settings[@]}"; do
            expect_setting "$1" "$symbol" y
        done
        expect_setting "$1" V4L2_FLASH_LED_CLASS m
        sed -e 's/^CONFIG_VIDEO_OV08D10=y$/CONFIG_VIDEO_OV08D10=m/' \
            -e 's/^CONFIG_VIDEO_OV13B10=y$/CONFIG_VIDEO_OV13B10=m/' \
            -e 's/^CONFIG_V4L2_FLASH_LED_CLASS=m$/# CONFIG_V4L2_FLASH_LED_CLASS is not set/' "$1"
        ;;
    enable)
        [[ $# -ge 2 ]]
        kernel=$1
        out=$2
        shift 2
        config=$out/.config
        before=$out/uke-camera-before.config
        inverse=$out/uke-camera-inverse.config
        [[ ! -e $before && ! -e $inverse ]]
        for symbol in "${settings[@]}"; do
            expect_setting "$config" "$symbol" m
        done
        [[ $(grep -Ec "^(# )?CONFIG_V4L2_FLASH_LED_CLASS(=| is not set$)" "$config") == 1 ]]
        grep -Fxq '# CONFIG_V4L2_FLASH_LED_CLASS is not set' "$config"
        cp -- "$config" "$before"
        bash "$kernel/scripts/config" --file "$config" --enable VIDEO_OV08D10 --enable VIDEO_OV13B10 --module V4L2_FLASH_LED_CLASS
        make -C "$kernel" O="$out" "$@" olddefconfig
        bash "$0" project "$config" > "$inverse"
        cmp -- "$before" "$inverse"
        ;;
    *) exit 64 ;;
esac
