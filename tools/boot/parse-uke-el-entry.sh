#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 3 || ! -f $3 ]]; then
    echo 'Usage: parse-uke-el-entry.sh BOOT_SHA256 ONLINE_MASK_OR_UNKNOWN ENTRY_LOG' >&2
    exit 64
fi

if (( $(stat -c '%s' -- "$3") > 16384 )); then
    echo 'Entry log exceeds 16 KiB' >&2
    exit 65
fi

here=$(cd -- "$(dirname -- "$0")" && pwd -P)
trace=$(sha256sum < "$3")
jq -Rn --arg boot "$1" --arg mask "$2" --arg trace "${trace%% *}" \
    -f "$here/parse-uke-el-entry.jq" < "$3"
