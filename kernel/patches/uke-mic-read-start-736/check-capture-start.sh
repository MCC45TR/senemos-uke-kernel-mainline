#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
source=$1
fixture=$2
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
for function in q6apm_pcm_capture_start_work event_handler q6apm_dai_trigger q6apm_pcm_period_quiesce; do
    awk -v name="$function" '/^static / && index($0, " " name "(") { emit=1 } emit { print } emit && /^}/ { exit }' "$source" >"$work/$function.inc"
    test -s "$work/$function.inc"
done
awk '/^\tif \(substream->stream == SNDRV_PCM_STREAM_CAPTURE &&$/ { emit=1 } emit { print } emit && /^\t}/ { exit }' "$source" >"$work/q6apm_prepare_reads.inc"
test -s "$work/q6apm_prepare_reads.inc"
"${CC:-gcc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter -I "$work" "$fixture" -o "$work/capture-test"
"$work/capture-test"
printf '%s\n' 'Eight PCM capture lifecycle cases passed.'
