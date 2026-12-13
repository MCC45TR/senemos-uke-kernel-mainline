/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
typedef uint64_t u64;
typedef uint32_t u32;
#define DIV_ROUND_UP(a, b) (((a) + (b) - 1) / (b))
#define DIV_ROUND_UP_ULL(a, b) DIV_ROUND_UP(a, b)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define NUM_MBS_PER_FRAME(h, w) (DIV_ROUND_UP(h, 16) * DIV_ROUND_UP(w, 16))
enum { DECODER, ENCODER };
enum { V4L2_PIX_FMT_P010, V4L2_PIX_FMT_VP9, V4L2_PIX_FMT_NV12,
       V4L2_PIX_FMT_QC10C, V4L2_PIX_FMT_HEVC };
