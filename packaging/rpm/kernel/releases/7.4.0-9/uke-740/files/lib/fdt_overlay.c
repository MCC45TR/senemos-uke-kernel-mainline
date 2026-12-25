// SPDX-License-Identifier: GPL-2.0-only
#include <linux/libfdt_env.h>
#include <linux/kstrtox.h>
#define strtoul simple_strtoul
#include "../scripts/dtc/libfdt/fdt_overlay.c"
