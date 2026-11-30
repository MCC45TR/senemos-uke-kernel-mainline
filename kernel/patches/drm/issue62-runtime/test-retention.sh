#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
fb=$(realpath -e "$1")
encoder=$(realpath -e "$2")
output=$(realpath -m "$3")
fixture=$(dirname -- "$0")/test-retention.c
mkdir -p "$output"
awk '
    /^#define UKE_SCANOUT_VMA_LIMIT / { emit=1 }
    /^static const struct drm_framebuffer_funcs / { emit=0 }
    /^static void msm_framebuffer_unpin_planes\(/ { emit=1 }
    /^uint32_t msm_framebuffer_iova\(/ { emit=0 }
    emit { print }
' "$fb" > "$output/msm-fb-actual.inc"
sed -n '/^int dpu_encoder_prepare_wb_job(/,/^}/p; /^void dpu_encoder_cleanup_wb_job(/,/^}/p' "$encoder" > "$output/dpu-wb-actual.inc"
for compiler in gcc clang; do
    "$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror \
        -fsanitize=undefined -fno-sanitize-recover=undefined \
        -I"$output" "$fixture" -o "$output/test-$compiler"
    "$output/test-$compiler"
done
