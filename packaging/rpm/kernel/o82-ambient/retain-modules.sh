#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
modules=$(realpath -e "${1:?installed kernel module directory}")
baseline=${2:-"$assets/retained-modules.txt"}
[[ -s "$baseline" ]]
sort -cu "$baseline"
list=$(mktemp)
trap 'unlink "$list"' EXIT
find "$modules" -type f -printf '%P\n' |
    sed -nE 's@^(.*\.ko)(\.(xz|gz|zst))?$@\1@p' |
    sort -u > "$list"
[[ -s "$list" ]]
missing=$(comm -23 "$baseline" "$list")
if [[ -n "$missing" ]]; then
    printf 'Inherited kernel modules missing:\n%s\n' "$missing" >&2
    exit 1
fi
printf 'Retained all %s inherited kernel modules.\n' "$(wc -l < "$baseline")"
