#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$1/drivers/gpu/drm/msm
work=$2
{
    sed -n '/^void msm_gem_vma_[gp][eu]t(/,/^}/p' "$src/msm_gem.c"
    sed -n -e '/^static void msm_gem_dmabuf_release(/,/^}/p' \
           -e '/^struct drm_gem_object \*msm_gem_prime_import(/,/^}/p' \
           -e '/^struct dma_buf \*msm_gem_prime_export(/,/^}/p' "$src/msm_gem_prime.c"
} >"$work/prime-under-test.h"
cp -- prime.c "$work/"
