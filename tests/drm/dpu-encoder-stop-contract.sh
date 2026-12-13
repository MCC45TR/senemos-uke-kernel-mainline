#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
file=${1:?Supply the DPU encoder source}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cat >"$tmp/test.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>

enum { DPU_ENC_DISABLED = 1, DPU_ENC_ENABLED };
struct dpu_encoder_phys {
    struct { void (*disable)(struct dpu_encoder_phys *); } ops;
    int identity, enable_state, retire_disable_error, stop_result;
    bool fitted_master;
};
struct dpu_encoder_virt {
    struct dpu_encoder_phys *cur_master, *cur_slave, *phys_encs[3];
    int num_phys_encs, retire_stop_error;
};
static bool dpu_encoder_uke_split_flush(struct dpu_encoder_phys *encoder)
{
    return encoder->fitted_master;
}
static int calls[3], count;
static void disable(struct dpu_encoder_phys *encoder)
{
    assert(count < 3);
    assert(encoder->retire_disable_error == -EINPROGRESS);
    calls[count++] = encoder->identity;
    encoder->retire_disable_error = encoder->stop_result;
    encoder->enable_state = DPU_ENC_DISABLED;
}
C
awk '
    /^static void dpu_encoder_disable_phys\(/ { emit=1 }
    /^static void dpu_encoder_virt_atomic_disable\(/ { exit }
    emit { print }
' "$file" >>"$tmp/test.c"
cat >>"$tmp/test.c" <<'C'
static struct dpu_encoder_phys encoder(int id, bool fitted, int error)
{
    return (struct dpu_encoder_phys){ .ops.disable = disable, .identity = id,
        .enable_state = DPU_ENC_ENABLED, .stop_result = error, .fitted_master = fitted };
}
int main(void)
{
    struct dpu_encoder_phys master = encoder(1, true, -ETIMEDOUT);
    struct dpu_encoder_phys slave = encoder(2, false, -EBUSY);
    struct dpu_encoder_virt virt = { .cur_master = &master, .cur_slave = &slave,
        .phys_encs = {&master, &slave}, .num_phys_encs = 2 };
    dpu_encoder_disable_phys_encoders(&virt);
    assert(count == 2 && calls[0] == 1 && calls[1] == 2);
    assert(virt.retire_stop_error == -ETIMEDOUT && slave.retire_disable_error == -EBUSY);

    master = encoder(1, false, 0);
    slave = encoder(2, false, 0);
    struct dpu_encoder_phys extra = encoder(3, false, 0);
    virt.phys_encs[2] = &extra;
    virt.num_phys_encs = 3;
    virt.retire_stop_error = 0;
    count = 0;
    dpu_encoder_disable_phys_encoders(&virt);
    assert(count == 3 && calls[0] == 2 && calls[1] == 3 && calls[2] == 1);
    assert(virt.retire_stop_error == 0);

    master = encoder(1, false, 0);
    virt = (struct dpu_encoder_virt){ .cur_master = &master, .cur_slave = &master,
        .phys_encs = {&master}, .num_phys_encs = 1 };
    count = 0;
    dpu_encoder_disable_phys_encoders(&virt);
    assert(count == 1 && calls[0] == 1);

    extra = encoder(3, false, 0);
    extra.ops.disable = NULL;
    virt = (struct dpu_encoder_virt){ .phys_encs = {&extra}, .num_phys_encs = 1 };
    count = 0;
    dpu_encoder_disable_phys_encoders(&virt);
    assert(count == 0 && virt.retire_stop_error == -EINPROGRESS);
    puts("Bonded shutdown order, generic ordering and preserved retirement errors passed");
    return 0;
}
C
"${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
