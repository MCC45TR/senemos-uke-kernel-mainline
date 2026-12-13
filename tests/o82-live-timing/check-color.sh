#!/usr/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
rel=drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
for stage in base candidate; do
    sed -n '/^static void _dpu_crtc_setup_cp_blocks(/,/^}/p' "$stage/$rel" > "$tmp/actual-color.inc"
    test "$(wc -l < "$tmp/actual-color.inc")" -gt 65
    "${CC:-gcc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-variable -g -no-pie \
        -fsanitize=address,undefined -I "$tmp" check-color.c -o "$tmp/check-color"
    if [[ "$stage" = base ]]; then
        "$tmp/check-color" baseline
    else
        "$tmp/check-color"
    fi
done
