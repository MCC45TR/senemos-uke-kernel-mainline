#!/usr/bin/env bash
set -euo pipefail

source_file=$(realpath -e -- "$1")
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
work=$(mktemp -d)
trap 'rm -f -- "$work/probe.inc" "$work/check"; rmdir -- "$work"' EXIT
ulimit -c 0

awk '
    /^#define HPD_PROBE_(PENDING|LEVEL)[[:space:]]/ {print; next}
    /^static void drm_bridge_connector_probe_hpd\(/ {emit=1}
    /^static void drm_bridge_connector_hpd_cb\(/ {emit=0}
    emit {print}
' "$source_file" | awk '
    /^#define HPD_PROBE_(PENDING|LEVEL)[[:space:]]/ {definition[++n]=$0; next}
    {code[++line_count]=$0}
    END {
        if (n != 2) exit 1
        for (i=1; i<=n; i++) print definition[i]
        for (i=1; i<=line_count; i++) print code[i]
    }
' > "$work/probe.inc"

"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -O2 \
    -fsanitize=undefined -fno-sanitize-recover=undefined \
    -I"$work" "$assets/check-hpd-probe.c" -o "$work/check"
"$work/check"
