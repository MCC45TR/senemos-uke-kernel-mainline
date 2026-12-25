#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run the cold ownership and session checks in process-private memory.
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
media=$(realpath -e "$1/drivers/media/platform/qcom")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
sed -n '/^#define EVA_IPC_BASE /,/^static bool eva_ipc_topology(/{ /^static bool eva_ipc_topology(/!p; }' \
    "$media/sm7675-eva-platform.c" >eva-reader.h
# Extract only the CPU-side pair layout and descriptor builder.
sed -n '/^struct uke_eva_dme_dma_region {/,/^struct uke_eva_dma {/{ /^struct uke_eva_dma {/!p; }' \
    "$media/uke-eva-dma.h" >eva-pair.h
echo 'struct uke_eva_dma { struct uke_eva_dme_dma_pair dme_pair; };' >>eva-pair.h
sed -n '/^static struct uke_eva_dme_buffer$/,/^}/p
        /^int uke_eva_dma_dme_pair_frame(/,/^}/p' "$media/uke-eva-dma.c" >>eva-pair.h
owner_flags=()
if grep -q "^static int eva_ipc_start(" "$media/sm7675-eva-platform.c"; then
    sed -n '/^static int eva_ipc_claim(/,/^}/p
            /^static int eva_ipc_start(.*)$/,/^}/p
            /^static int eva_ipc_ack(.*)$/,/^}/p' "$media/sm7675-eva-platform.c" >eva-owner.h
    sed -n '/^static int sm7675_eva_start(.*)$/,/^}/p
            /^static ssize_t selftest_store(/,/^}/p' "$media/sm7675-eva-platform.c" >eva-session.h
    owner_flags=(-DTEST_EVA_OWNER)
fi
[[ ${owner_flags[0]:-} == -DTEST_EVA_OWNER ]]
for cc in gcc clang; do
    "$cc" -std=gnu11 -Wall -Werror -O2 -I. -I"$media" "${owner_flags[@]}" \
        -fsanitize=undefined -fno-sanitize-recover=all -c "$here/pc-camera-ipc.c" -o ipc.o
    gcc -fsanitize=undefined ipc.o -o ipc
    ./ipc
done
