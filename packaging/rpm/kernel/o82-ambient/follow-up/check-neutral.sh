#!/usr/bin/bash
set -Eeuo pipefail
src=${1:?kernel source}/drivers/gpu/drm/panel/panel-xiaomi-o82-ambient.h
out=${2:?fixture output}
mkdir -p "$out"
cat > "$out/neutral.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stddef.h>
struct o82_panel { const void *ambient_blob; };
static int prepare_atomic_state(struct o82_panel *ctx, int shift)
{
C
awk '/^static int o82_ambient_commit\(/ { commit=1 }
     commit && /^[[:space:]]*\/\* With no correction to apply or restore,/ { found=1 }
     commit && /^[[:space:]]*state = drm_atomic_commit_alloc/ { exit !found }
     found { print }' "$src" >> "$out/neutral.c"
cat >> "$out/neutral.c" <<'C'
    return 17;
}
int main(void)
{
    struct o82_panel idle = { NULL };
    struct o82_panel restoring = { &idle };
    assert(prepare_atomic_state(&idle, 0) == -EALREADY);
    assert(prepare_atomic_state(&idle, 1) == 17);
    assert(prepare_atomic_state(&idle, -1) == 17);
    assert(prepare_atomic_state(&restoring, 0) == 17);
    assert(prepare_atomic_state(&restoring, 1) == 17);
    return 0;
}
C
for cc in gcc clang; do
    "$cc" -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined -fno-omit-frame-pointer "$out/neutral.c" -o "$out/neutral-$cc"
    ASAN_OPTIONS=detect_leaks=0 "$out/neutral-$cc"
    printf '%s passed neutral fast path, first correction and owned restoration fixtures.\n' "$cc"
done
