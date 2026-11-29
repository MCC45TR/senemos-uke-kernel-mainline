#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
source=$1/drivers/gpu/drm/msm/msm_drv.c
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
awk '/^static int msm_open\(/ { open_function=1 } open_function { print } open_function && /^}/ { exit }' "$source" >"$work/msm-open.h"
test -s "$work/msm-open.h"
cat >"$work/check.c" <<'CFILE'
#include <assert.h>
#include <stdbool.h>

#define DRIVER_RENDER (1U << 0)
#define DRIVER_MODESET (1U << 1)
struct drm_device { unsigned int features; };
struct drm_file { int context_result; };
static unsigned int loads;
static unsigned int contexts;

static bool drm_core_check_feature(struct drm_device *dev, unsigned int feature)
{
    return (dev->features & feature) == feature;
}

static void load_gpu(struct drm_device *dev)
{
    assert(drm_core_check_feature(dev, DRIVER_RENDER));
    ++loads;
}

static int context_init(struct drm_device *dev, struct drm_file *file)
{
    assert(dev);
    ++contexts;
    return file->context_result;
}

#include "msm-open.h"

int main(void)
{
    struct drm_device kms = { DRIVER_MODESET };
    struct drm_device gpu = { DRIVER_RENDER };
    struct drm_device combined = { DRIVER_MODESET | DRIVER_RENDER };
    struct drm_file file = { .context_result = -12 };
    assert(msm_open(&kms, &file) == -12 && loads == 0 && contexts == 1);
    file.context_result = 0;
    assert(msm_open(&gpu, &file) == 0 && loads == 1 && contexts == 2);
    assert(msm_open(&combined, &file) == 0 && loads == 2 && contexts == 3);
    return 0;
}
CFILE
"${CC:-gcc}" -std=c11 -Wall -Wextra -Werror "$work/check.c" -o "$work/check"
"$work/check"
printf '%s\n' 'KMS-only, GPU-only and combined control paths passed.'
