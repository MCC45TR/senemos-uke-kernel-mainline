#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -eq 1 || ( $# -eq 2 && $2 == --syntax-only ) ]]
src=$(realpath -e -- "$1")/drivers/media/platform/qcom/iris
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
extract() {
    pat="$2" stop="$3" awk '
        $0 ~ ENVIRON["pat"] {keep=1;found++}
        keep {print}
        keep && $0 ~ ENVIRON["stop"] {keep=0;closed++}
        END{if (found!=1 || closed!=1)exit 1}
    ' "$src/$1"
}
{
    cat "$assets/fixture.h"
    extract iris_platform_common.h '^struct bw_info \{' '^};'
    extract iris_platform_common.h '^struct icc_vote_data \{' '^};'
    extract iris_platform_common.h '^struct platform_inst_caps \{' '^};'
    extract iris_platform_vpu3x.c '^static const struct bw_info iris_bw_table_dec_vpu3x\[' '^};'
    extract iris_platform_sm7675.h '^#define SM7675_CAPS\(' '^}'
    extract iris_platform_sm7675.h '^static const struct platform_inst_caps sm7675_vp9_dec_caps =' ';$'
    cat "$assets/fixture.inc"
    extract iris_power.c '^static u32 iris_vp9_linear_bw\(' '^}'
    extract iris_power.c '^static u32 iris_calc_bw\(' '^}'
    cat "$assets/tests.inc"
} >"$tmp/check.c"
flags=(-std=c11 -O2 -Wall -Wextra -Werror)
if [[ ${2:-} == --syntax-only ]];then
    "${CC:-cc}" "${flags[@]}" -fsyntax-only "$tmp/check.c"
else
    "${CC:-cc}" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$tmp/check.c" -o "$tmp/check"
    "$tmp/check"
fi
