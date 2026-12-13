#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 2 ]]
source_file=$1/sound/soc/qcom/qdsp6/q6apm-dai.c
assets=$(cd -- "$(dirname "$0")" && pwd -P)
out=$2
sed -n '/^enum q6apm_drain_state {/,/^};/p' "$source_file" > "$out/drain-state.h"
sed -n -e '/^static void q6apm_compr_drain_work(/,/^}/p' \
       -e '/^static int q6apm_compr_submit(/,/^}/p' \
       -e '/^static void event_handler_compr(/,/^}/p' \
       -e '/^static int q6apm_dai_compr_trigger(/,/^}/p' \
       -e '/^static int q6apm_compr_copy(/,/^}/p' "$source_file" > "$out/drain-code.h"
grep -Fq 'INIT_WORK(&prtd->drain_work, q6apm_compr_drain_work);' "$source_file"
sed -n '/^static int q6apm_dai_compr_free(/,/^}/p' "$source_file" | awk '
    /q6apm_graph_close\(/ {close_at = NR}
    /cancel_work_sync\(&prtd->drain_work\)/ {cancel_at = NR}
    /kfree\(prtd\)/ {free_at = NR}
    END {exit !(close_at && close_at < cancel_at && cancel_at < free_at)}
'
cp -- "$assets/drain.c" "$out/"
