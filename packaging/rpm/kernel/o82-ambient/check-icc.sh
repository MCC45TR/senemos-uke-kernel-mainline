#!/usr/bin/bash
set -Eeuo pipefail
kernel=$(realpath -e "${1:?prepared kernel source}")
out=$(realpath -m "${2:?test output}")
mkdir -p "$out"
source="$kernel/drivers/gpu/drm/panel/panel-xiaomi-o82-factory-icc.h"
sed -n '/^#define O82_ICC_/p; /^static bool o82_factory_icc_valid(/,/^}/p' \
    "$source" > "$out/factory-icc.inc"
cat > "$out/check.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;

static u32 get_unaligned_be32(const u8 *p)
{
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}
static void put32(u8 *p, u32 n)
{
    p[0] = n >> 24;
    p[1] = n >> 16;
    p[2] = n >> 8;
    p[3] = n;
}
#include "factory-icc.inc"

static void make(u8 buf[320])
{
    memset(buf, 0, 320);
    put32(buf, 320);
    buf[8] = 2;
    memcpy(buf + 12, "mntrRGB XYZ ", 12);
    memcpy(buf + 36, "acsp", 4);
    put32(buf + 128, 2);
    memcpy(buf + 132, "B2A0", 4);
    put32(buf + 136, 156);
    put32(buf + 140, 64);
    memcpy(buf + 144, "B2A1", 4);
    put32(buf + 148, 220);
    put32(buf + 152, 64);
    memcpy(buf + 156, "mft2", 4);
    memcpy(buf + 220, "mft2", 4);
}

int main(void)
{
    u8 buf[320];

    make(buf);
    assert(o82_factory_icc_valid(buf, sizeof(buf)));
    assert(!o82_factory_icc_valid(buf, 131));
    assert(!o82_factory_icc_valid(buf, sizeof(buf) - 1));
    put32(buf + 128, UINT32_MAX);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    memcpy(buf + 144, "vcgt", 4);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    memcpy(buf + 144, "B2A0", 4);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    put32(buf + 148, 132);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    put32(buf + 148, 221);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    put32(buf + 152, UINT32_MAX);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    memcpy(buf + 220, "mAB ", 4);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    memcpy(buf + 12, "prtr", 4);
    assert(!o82_factory_icc_valid(buf, sizeof(buf)));
    make(buf);
    put32(buf + 148, 156);
    assert(o82_factory_icc_valid(buf, sizeof(buf)));
    puts("O82 factory ICC format and refusal fixtures passed.");
}
C
for compiler in gcc clang; do
    "$compiler" -O2 -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
        -fno-omit-frame-pointer "$out/check.c" -o "$out/${compiler}-o82-factory-icc"
    ASAN_OPTIONS=detect_leaks=0 "$out/${compiler}-o82-factory-icc"
done
