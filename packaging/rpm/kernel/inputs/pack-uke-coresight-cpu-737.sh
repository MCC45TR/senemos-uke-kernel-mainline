#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd -P)
name=uke-coresight-cpu-737
assets=$root/kernel/patches/hwtracing
epoch=0
mode="u=rwX,go=rX"
if (( $# > 0 )); then
    if [[ $# != 2 || $1 != --published-epoch || ! $2 =~ ^[0-9]+$ ]]; then
        printf 'Run without arguments or use --published-epoch SECONDS.\n' >&2
        exit 2
    fi
    epoch=$2
    mode="u=rwX,go="
fi
(cd "$assets/$name" && sha256sum --check --strict SHA256SUMS >&2)
tar --sort=name --mtime="@$epoch" --owner=0 --group=0 --numeric-owner --format=gnu \
    --mode="$mode" -C "$assets" -cf - "$name" | xz -T2 -6
