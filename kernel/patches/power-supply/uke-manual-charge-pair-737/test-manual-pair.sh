#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
source_file=$1
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=$(mktemp -d)
trap 'rm -rf -- "$build"' EXIT
awk '
    /^static (bool|int) qcom_battmgr_uke_manual_pair(_matches)?\(/ { copy=1; found++ }
    copy { print }
    copy && /^}/ { copy=0 }
    END { if (found != 2 || copy) exit 1 }
' "$source_file" > "$build/manual-pair.inc"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I "$build" "$assets/manual-pair-fixture.c" -o "$build/manual-pair-fixture"
"$build/manual-pair-fixture"
