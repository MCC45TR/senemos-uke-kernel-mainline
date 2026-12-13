#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
source=$1
output=$2
fixture=$(dirname -- "$0")/test-o82-scanout-vma.c

mkdir -p "$output"
awk '
    /^#define UKE_SCANOUT_VMA_LIMIT / { print_helpers=1 }
    /^static int msm_framebuffer_dirtyfb\(/ { print_helpers=0 }
    /^static void msm_framebuffer_unpin\(/ { print_commit=1 }
    /^uint32_t msm_framebuffer_iova\(/ { print_commit=0 }
    print_helpers || print_commit { print }
' "$source" > "$output/msm-fb-actual.inc"

encoder=${source%/msm_fb.c}/disp/dpu1/dpu_encoder.c
sed -n '/^int dpu_encoder_prepare_wb_job(/,/^}/p; /^void dpu_encoder_cleanup_wb_job(/,/^}/p' "$encoder" > "$output/dpu-wb-actual.inc"

for compiler in gcc clang; do
    "$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror \
        -fsanitize=undefined -fno-sanitize-recover=undefined \
        -I"$output" "$fixture" -o "$output/test-$compiler"
    "$output/test-$compiler"
done
