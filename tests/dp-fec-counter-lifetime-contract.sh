#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 3 ]]
tree=$(realpath -e -- "$1")
compiler=$2
out=$(realpath -m -- "$3")
dp=$tree/drivers/gpu/drm/msm/dp

cat > "$out.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#define READ_ONCE(value) (value)
#define WRITE_ONCE(field, value) ((field) = (value))
#define smp_load_acquire(field) (*(field))
#define smp_store_release(field, value) (*(field) = (value))

struct msm_dp_panel {
	bool dsc_active;
	bool dsc_counter_valid;
	unsigned int dsc_uncorrected;
};

struct readback {
	bool valid;
	unsigned int count;
};

static struct readback counter(bool active, struct msm_dp_panel *panel)
{
	bool dsc_active, dsc_counter_valid;
C
sed -n '/^[[:space:]]*dsc_active = active && smp_load_acquire/p; /^[[:space:]]*dsc_counter_valid = dsc_active && READ_ONCE/p' \
    "$dp/dp_display.c" >> "$out.c"
printf '\treturn (struct readback){' >> "$out.c"
sed -n 's/^[[:space:]]*\(dsc_counter_valid, dsc_counter_valid ? panel->dsc_uncorrected : 0\));$/\1};/p' \
    "$dp/dp_display.c" >> "$out.c"
cat >> "$out.c" <<'C'
}

static void new_stream(struct msm_dp_panel *panel)
{
C
sed -n '/^[[:space:]]*WRITE_ONCE(panel->dsc_counter_valid, false);$/p; /^[[:space:]]*smp_store_release(\&panel->dsc_active, true);$/p' \
    "$dp/dp_ctrl.c" >> "$out.c"
cat >> "$out.c" <<'C'
}

int main(void)
{
	struct msm_dp_panel panel = {true, true, 37};

	assert(counter(true, &panel).valid && counter(true, &panel).count == 37);
	assert(!counter(false, &panel).valid && counter(false, &panel).count == 0);
	panel.dsc_active = false;
	assert(!counter(true, &panel).valid && counter(true, &panel).count == 0);

	new_stream(&panel);
	assert(panel.dsc_active && !counter(true, &panel).valid);
	assert(counter(true, &panel).count == 0);
	panel.dsc_uncorrected = 0;
	panel.dsc_counter_valid = true;
	assert(counter(true, &panel).valid && counter(true, &panel).count == 0);

	puts("DP FEC counter stream lifetime and old-sample refusal verified.");
}
C

"$compiler" -std=c11 -Wall -Wextra -Werror -O2 "$out.c" -o "$out"
"$out"
