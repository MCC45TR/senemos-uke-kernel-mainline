// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
enum nvt_uke_variant { NVT_UKE_CSOT, NVT_UKE_TIANMA };
#define get_unaligned_le16(p) ((p)[0] | (p)[1] << 8)
