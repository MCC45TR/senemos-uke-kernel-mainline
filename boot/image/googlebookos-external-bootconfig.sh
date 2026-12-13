#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 2 || ! -f $1 || ! $2 =~ ^[ab]$ ]]; then
    printf 'Usage: %s EXTERNAL_GPT_JSON {a|b}\n' "${0##*/}" >&2
    exit 64
fi

if ! uuid=$(jq -ser --arg name "boot_$2" '
    def guid: "^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$";
    select(length == 1) | .[0].partitiontable |
    select(.label == "gpt" and (.sectorsize == 512 or .sectorsize == 4096)) |
    .partitions as $partitions |
    [$partitions[] | select(.name == $name)] |
    select(length == 1) | .[0] |
    select((.start | type) == "number" and .start > 0 and
           (.size | type) == "number" and .size > 0 and (.uuid | type) == "string") |
    (.uuid | ascii_downcase) as $uuid |
    select(($uuid | test(guid)) and $uuid != "00000000-0000-0000-0000-000000000000") |
    select([$partitions[] | select(((.uuid // "") | ascii_downcase) == $uuid)] | length == 1) |
    $uuid
' -- "$1"); then
    printf 'Expected one boot_%s partition with a unique GPT partition UUID.\n' "$2" >&2
    exit 1
fi

directory=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
sed -e '/^androidboot\.boot_devices=/d' -e '/^androidboot\.bootdevice=/d' \
    "$directory/googlebookos-uke.bootconfig"
printf 'androidboot.boot_part_uuid=%s\n' "$uuid"
