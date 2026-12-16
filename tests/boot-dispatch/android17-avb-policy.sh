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

# Lengths cover the header and two aligned blocks, excluding partition
# padding. Use distinct structures to test root-before-child ordering.
write_word header 19 '\100'
write_word header 27 '\100'
truncate -s 384 header
cp header child
write_word child 350 'C'
sum=$(cat header child | sha256sum | cut -d' ' -f1)
cp header root
truncate -s 8192 root
truncate -s 4096 child
cp root original
handoff=("$inspector" --check-android-avb-handoff root child cmdline config)
printf 'androidboot.vbmeta.hash_alg=sha256 androidboot.vbmeta.size=768\n' > cmdline
printf 'androidboot.vbmeta.digest = "%s"\n' "$sum" > config
"${handoff[@]}"
refuse() {
    if "${handoff[@]}" 2>error; then echo "Unexpected handoff accepted: $1" >&2; exit 1; fi
}
write_word child 400 'P'
"${handoff[@]}"
write_word child 350 'D'
refuse 'changed child'
write_word child 350 'C'
for pos in 12 19 20 27 123 350; do
    write_word root "$pos" '\1'
    refuse "bad root byte $pos"
    cp original root
done
truncate -s 383 root
refuse truncated
cp original root
for field in size=8192 hash_alg=sha512 digest=0; do
    sed -i "s/\$/ androidboot.vbmeta.$field/" cmdline
    refuse "$field"
    sed -i 's/ [^ ]*$//' cmdline
done
sed -i 's/768/8192/' cmdline
refuse 'padding included'
sed -i 's/8192/768/' cmdline
: >config
refuse 'missing digest'
sed -i "s/\$/ androidboot.vbmeta.digest=$sum/" cmdline
"${handoff[@]}"
echo 'Uke AVB handoff length and digest checks passed.'
