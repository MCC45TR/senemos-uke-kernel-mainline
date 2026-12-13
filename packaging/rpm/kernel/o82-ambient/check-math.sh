#!/usr/bin/bash
set -Eeuo pipefail
kernel=$(realpath -e "${1:?prepared kernel source}")
out=$(realpath -m "${2:?test output}")
mkdir -p "$out"
model="$kernel/drivers/gpu/drm/panel/panel-xiaomi-o82-ambient.h"
sed -n '/^#define O82_AMBIENT_/p; /^static s32 o82_ambient_target(/,/^}/p; /^static u16 o82_ambient_attenuate(/,/^}/p' \
    "$model" > "$out/ambient-math.inc"
cat > "$out/check.c" <<'C'
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define min_t(t, a, b) min((t)(a), (t)(b))
#define div_u64(a, b) ((a) / (b))
#define DIV_ROUND_CLOSEST(a, b) (((a) + (b)/2) / (b))
#include "ambient-math.inc"

int main(void)
{
    assert(o82_ambient_target(0, 0) == 0);
    assert(o82_ambient_target(6500, 6500) == 0);
    assert(o82_ambient_target(6380, 6500) == 0);
    assert(o82_ambient_target(6630, 6500) == 0);
    assert(o82_ambient_target(2000, 6500) == -O82_AMBIENT_ONE);
    assert(o82_ambient_target(6500, 2000) == O82_AMBIENT_ONE);
    assert(o82_ambient_target(6100, 7100) < 0);
    assert(o82_ambient_target(7100, 6100) > 0);
    assert(o82_ambient_target(2147483647, 1) == O82_AMBIENT_ONE);
    assert(o82_ambient_target(1, 2147483647) == -O82_AMBIENT_ONE);
    for (unsigned int strength = 0; strength <= O82_AMBIENT_ONE; strength += 32) {
        unsigned int previous = 0;
        for (unsigned int value = 0; value <= UINT16_MAX; ++value) {
            const unsigned int out = o82_ambient_attenuate(value, strength);
            assert(out >= previous && out <= value);
            if (!strength)
                assert(out == value);
            previous = out;
        }
    }
    assert(o82_ambient_attenuate(UINT16_MAX, O82_AMBIENT_ONE) > 60000);
    assert(o82_ambient_attenuate(UINT16_MAX, O82_AMBIENT_ONE) < 60500);
    puts("Native O82 ambient ratio and monotonic 16-bit channel tests passed.");
}
C
for compiler in gcc clang; do
    "$compiler" -O2 -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
        "$out/check.c" -o "$out/${compiler}-o82-ambient"
    ASAN_OPTIONS=detect_leaks=0 "$out/${compiler}-o82-ambient"
done
