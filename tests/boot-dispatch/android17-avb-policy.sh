#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Header policy only. These synthetic headers contain no signatures.
set -Eeuo pipefail
[[ $# == 1 ]]
inspector=$(realpath -e -- "$1")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
printf 'AVB0' >header
truncate -s 256 header
write_word() {
    printf "%b" "$3" | dd of="$1" bs=1 seek="$2" conv=notrunc status=none
}
write_word header 28 '\0\0\0\2'
test_policy=("$inspector" --check-android-avb-policy root child)
for target in root child; do
    cp header root
    cp header child
    "${test_policy[@]}"
    for flag in '\0\0\0\1' '\0\0\0\2' '\0\0\0\3' '\1\0\0\0'; do
        write_word "$target" 120 "$flag"
        if "${test_policy[@]}" 2>error; then exit 1; fi
        grep -q 'verification flags must be zero' error
    done
    for algo in '\0\0\0\0' '\0\0\0\377'; do
        cp header "$target"
        write_word "$target" 28 "$algo"
        if "${test_policy[@]}" 2>error; then exit 1; fi
        grep -q 'unsupported Android AVB' error
    done
    cp header "$target"
    write_word "$target" 0 NONE
    if "${test_policy[@]}" 2>error; then exit 1; fi
    truncate -s 124 "$target"
    if "${test_policy[@]}" 2>error; then exit 1; fi
done
echo 'Root and child AVB header policy checks passed.'
